#include "async_pipeline.hpp"
#include "task_scheduler.hpp"

#include <cassert>
#include <iostream>
#include <vector>
#include <atomic>

using namespace async;

// Test helpers
Task<int> add_one(int x) {
    co_return x + 1;
}

Task<int> recursive_add(int x, int depth) {
    if (depth <= 0) {
        co_return x;
    }
    int result = co_await recursive_add(x + 1, depth - 1);
    co_return result;
}

Task<void> void_task() {
    co_return;
}

void test_basic_task() {
    std::cout << "Testing basic task..." << std::endl;

    auto task = add_one(41);
    int result = task.get();
    assert(result == 42);

    std::cout << "  Basic task: PASS" << std::endl;
}

void test_void_task() {
    std::cout << "Testing void task..." << std::endl;

    auto task = void_task();
    task.get(); // Should not throw

    std::cout << "  Void task: PASS" << std::endl;
}

void test_task_chaining() {
    std::cout << "Testing task chaining..." << std::endl;

    auto task = recursive_add(0, 10);
    int result = task.get();
    assert(result == 10);

    std::cout << "  Task chaining: PASS" << std::endl;
}

void test_executor() {
    std::cout << "Testing executor..." << std::endl;

    Executor executor(2);
    std::atomic<int> counter{0};

    for (int i = 0; i < 100; ++i) {
        executor.spawn([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    // Wait for tasks to complete
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    assert(counter.load() == 100);
    std::cout << "  Executor: PASS" << std::endl;
}

void test_work_stealing_scheduler() {
    std::cout << "Testing work stealing scheduler..." << std::endl;

    WorkStealingScheduler scheduler(4);
    std::atomic<int> counter{0};

    for (int i = 0; i < 1000; ++i) {
        scheduler.schedule([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    scheduler.run_until_complete();

    // Allow some time for completion
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    assert(counter.load() == 1000);
    std::cout << "  Work stealing scheduler: PASS" << std::endl;
}

void test_simple_scheduler() {
    std::cout << "Testing simple scheduler..." << std::endl;

    SimpleScheduler scheduler;
    std::vector<Task<int>> tasks;

    for (int i = 0; i < 10; ++i) {
        tasks.push_back(add_one(i));
        scheduler.schedule(tasks.back().handle());
    }

    scheduler.run();

    int sum = 0;
    for (auto& task : tasks) {
        sum += task.get();
    }

    // Sum of (i+1) for i in 0..9 = 1+2+...+10 = 55
    assert(sum == 55);

    std::cout << "  Simple scheduler: PASS" << std::endl;
}

void test_channel() {
    std::cout << "Testing async channel..." << std::endl;

    AsyncChannel<int> channel(4);

    // Send some values
    for (int i = 0; i < 3; ++i) {
        auto sender = channel.sender();
        sender.set_value(i);
        sender.send();
    }

    // Receive values
    for (int i = 0; i < 3; ++i) {
        auto receiver = channel.receiver();
        auto value = receiver.await_resume();
        assert(value.has_value());
        assert(*value == i);
    }

    channel.close();
    assert(channel.is_closed());

    std::cout << "  Async channel: PASS" << std::endl;
}

void test_timer_queue() {
    std::cout << "Testing timer queue..." << std::endl;

    TimerQueue timers;

    auto now = std::chrono::steady_clock::now();
    std::coroutine_handle<> dummy_handle = std::noop_coroutine();

    // Schedule some timers
    timers.schedule_at(now - std::chrono::milliseconds(10), dummy_handle);
    timers.schedule_at(now + std::chrono::milliseconds(100), dummy_handle);

    // One should be ready immediately
    auto ready = timers.get_ready();
    assert(ready.size() == 1);

    // One should still be pending
    assert(!timers.empty());
    assert(timers.next_deadline().has_value());

    std::cout << "  Timer queue: PASS" << std::endl;
}

Task<int> yielding_task() {
    int sum = 0;
    for (int i = 0; i < 5; ++i) {
        sum += i;
        co_await yield();
    }
    co_return sum;
}

void test_yield() {
    std::cout << "Testing yield awaitable..." << std::endl;

    auto task = yielding_task();
    int result = task.get();
    assert(result == 0 + 1 + 2 + 3 + 4);

    std::cout << "  Yield awaitable: PASS" << std::endl;
}

int main() {
    std::cout << "=== Async I/O Tests ===" << std::endl;

    test_basic_task();
    test_void_task();
    test_task_chaining();
    test_executor();
    test_work_stealing_scheduler();
    test_simple_scheduler();
    test_channel();
    test_timer_queue();
    test_yield();

    std::cout << "\n=== All tests passed! ===" << std::endl;
    return 0;
}
