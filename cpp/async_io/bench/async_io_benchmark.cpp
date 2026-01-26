#include <benchmark/benchmark.h>
#include "async_pipeline.hpp"
#include "task_scheduler.hpp"

#include <vector>
#include <chrono>
#include <atomic>

using namespace async;

//=============================================================================
// Task Creation Overhead
//=============================================================================

static Task<int> simple_task(int x) {
    co_return x + 1;
}

static void BM_TaskCreation(benchmark::State& state) {
    for (auto _ : state) {
        auto task = simple_task(42);
        auto result = task.get();
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_TaskCreation);

//=============================================================================
// Coroutine Suspend/Resume
//=============================================================================

static Task<int> yielding_task(int iterations) {
    int sum = 0;
    for (int i = 0; i < iterations; ++i) {
        sum += i;
        co_await yield();
    }
    co_return sum;
}

static void BM_CoroutineSuspendResume(benchmark::State& state) {
    const int iterations = static_cast<int>(state.range(0));

    for (auto _ : state) {
        auto task = yielding_task(iterations);
        auto result = task.get();
        benchmark::DoNotOptimize(result);
    }

    state.SetItemsProcessed(state.iterations() * iterations);
}

BENCHMARK(BM_CoroutineSuspendResume)->Range(1, 1024);

//=============================================================================
// Task Chaining
//=============================================================================

static Task<int> chained_task(int depth) {
    if (depth <= 0) {
        co_return 0;
    }
    int result = co_await chained_task(depth - 1);
    co_return result + 1;
}

static void BM_TaskChaining(benchmark::State& state) {
    const int depth = static_cast<int>(state.range(0));

    for (auto _ : state) {
        auto task = chained_task(depth);
        auto result = task.get();
        benchmark::DoNotOptimize(result);
    }

    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_TaskChaining)->Range(1, 64);

//=============================================================================
// Executor Throughput
//=============================================================================

static void BM_ExecutorThroughput(benchmark::State& state) {
    const int num_threads = static_cast<int>(state.range(0));
    const int num_tasks = 10000;

    Executor executor(num_threads);
    std::atomic<int> completed{0};

    for (auto _ : state) {
        completed.store(0);

        for (int i = 0; i < num_tasks; ++i) {
            executor.spawn([&completed]() {
                // Simulate some work
                volatile int x = 0;
                for (int j = 0; j < 100; ++j) {
                    x += j;
                }
                completed.fetch_add(1, std::memory_order_relaxed);
            });
        }

        // Wait for completion
        while (completed.load(std::memory_order_relaxed) < num_tasks) {
            std::this_thread::yield();
        }
    }

    state.SetItemsProcessed(state.iterations() * num_tasks);
    state.counters["tasks/sec"] = benchmark::Counter(
        static_cast<double>(num_tasks),
        benchmark::Counter::kIsIterationInvariantRate);
}

BENCHMARK(BM_ExecutorThroughput)->Arg(1)->Arg(2)->Arg(4)->Arg(8);

//=============================================================================
// Work Stealing Scheduler
//=============================================================================

static void BM_WorkStealingScheduler(benchmark::State& state) {
    const int num_threads = static_cast<int>(state.range(0));
    const int num_tasks = 10000;

    for (auto _ : state) {
        WorkStealingScheduler scheduler(num_threads);
        std::atomic<int> completed{0};

        for (int i = 0; i < num_tasks; ++i) {
            scheduler.schedule([&completed]() {
                volatile int x = 0;
                for (int j = 0; j < 100; ++j) {
                    x += j;
                }
                completed.fetch_add(1, std::memory_order_relaxed);
            });
        }

        scheduler.run_until_complete();
    }

    state.SetItemsProcessed(state.iterations() * num_tasks);
}

BENCHMARK(BM_WorkStealingScheduler)->Arg(1)->Arg(2)->Arg(4)->Arg(8);

//=============================================================================
// Channel Throughput
//=============================================================================

static Task<void> producer_task(AsyncChannel<int>& channel, int count) {
    for (int i = 0; i < count; ++i) {
        auto sender = channel.sender();
        sender.set_value(i);
        sender.send();
    }
    co_return;
}

static Task<int> consumer_task(AsyncChannel<int>& channel, int count) {
    int sum = 0;
    for (int i = 0; i < count; ++i) {
        auto receiver = channel.receiver();
        auto value = receiver.await_resume();
        if (value) {
            sum += *value;
        }
    }
    co_return sum;
}

static void BM_ChannelThroughput(benchmark::State& state) {
    const int count = static_cast<int>(state.range(0));

    for (auto _ : state) {
        AsyncChannel<int> channel(64);

        auto producer = producer_task(channel, count);
        auto consumer = consumer_task(channel, count);

        // Run both tasks
        while (!producer.done()) {
            producer.handle().resume();
            if (!consumer.done()) {
                consumer.handle().resume();
            }
        }

        while (!consumer.done()) {
            consumer.handle().resume();
        }

        benchmark::DoNotOptimize(consumer.get());
    }

    state.SetItemsProcessed(state.iterations() * count);
}

BENCHMARK(BM_ChannelThroughput)->Range(100, 10000);

//=============================================================================
// Memory Per Task
//=============================================================================

static Task<void> memory_task() {
    co_return;
}

static void BM_TaskMemoryOverhead(benchmark::State& state) {
    std::vector<Task<void>> tasks;
    tasks.reserve(1000);

    for (auto _ : state) {
        tasks.clear();

        for (int i = 0; i < 1000; ++i) {
            tasks.push_back(memory_task());
        }

        benchmark::DoNotOptimize(tasks.data());
    }

    // Report approximate memory per task
    // Note: This is a rough estimate based on Task structure size
    state.counters["bytes_per_task"] = sizeof(Task<void>) + sizeof(TaskPromise<void>);
}

BENCHMARK(BM_TaskMemoryOverhead);

//=============================================================================
// Concurrent Request Handling Simulation
//=============================================================================

static Task<int> handle_request(int request_id) {
    // Simulate some async work
    int result = request_id;
    for (int i = 0; i < 10; ++i) {
        result = (result * 31) ^ i;
        co_await yield();
    }
    co_return result;
}

static void BM_ConcurrentRequests(benchmark::State& state) {
    const int num_requests = static_cast<int>(state.range(0));
    const int num_threads = static_cast<int>(state.range(1));

    Executor executor(num_threads);

    for (auto _ : state) {
        std::atomic<int> completed{0};

        for (int i = 0; i < num_requests; ++i) {
            executor.spawn([i, &completed]() {
                auto task = handle_request(i);
                auto result = task.get();
                benchmark::DoNotOptimize(result);
                completed.fetch_add(1, std::memory_order_relaxed);
            });
        }

        while (completed.load(std::memory_order_relaxed) < num_requests) {
            std::this_thread::yield();
        }
    }

    state.SetItemsProcessed(state.iterations() * num_requests);
}

BENCHMARK(BM_ConcurrentRequests)
    ->Args({100, 1})
    ->Args({100, 4})
    ->Args({1000, 1})
    ->Args({1000, 4})
    ->Args({1000, 8});

//=============================================================================
// Simple Scheduler (single-threaded baseline)
//=============================================================================

static void BM_SimpleScheduler(benchmark::State& state) {
    const int num_tasks = static_cast<int>(state.range(0));

    for (auto _ : state) {
        SimpleScheduler scheduler;
        int completed = 0;

        for (int i = 0; i < num_tasks; ++i) {
            auto task = simple_task(i);
            scheduler.schedule(task.handle());
        }

        scheduler.run();
        benchmark::DoNotOptimize(completed);
    }

    state.SetItemsProcessed(state.iterations() * num_tasks);
}

BENCHMARK(BM_SimpleScheduler)->Range(100, 10000);

//=============================================================================
// Scheduler Overhead Comparison
//=============================================================================

static void BM_SchedulerOverhead_NoScheduler(benchmark::State& state) {
    const int num_tasks = 1000;

    for (auto _ : state) {
        int sum = 0;
        for (int i = 0; i < num_tasks; ++i) {
            auto task = simple_task(i);
            sum += task.get();
        }
        benchmark::DoNotOptimize(sum);
    }

    state.SetItemsProcessed(state.iterations() * num_tasks);
}

static void BM_SchedulerOverhead_WithExecutor(benchmark::State& state) {
    Executor executor(1);
    const int num_tasks = 1000;

    for (auto _ : state) {
        std::atomic<int> sum{0};
        std::atomic<int> completed{0};

        for (int i = 0; i < num_tasks; ++i) {
            executor.spawn([i, &sum, &completed]() {
                auto task = simple_task(i);
                sum.fetch_add(task.get(), std::memory_order_relaxed);
                completed.fetch_add(1, std::memory_order_relaxed);
            });
        }

        while (completed.load(std::memory_order_relaxed) < num_tasks) {
            std::this_thread::yield();
        }

        benchmark::DoNotOptimize(sum.load());
    }

    state.SetItemsProcessed(state.iterations() * num_tasks);
}

BENCHMARK(BM_SchedulerOverhead_NoScheduler);
BENCHMARK(BM_SchedulerOverhead_WithExecutor);

BENCHMARK_MAIN();
