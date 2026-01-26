#include <benchmark/benchmark.h>
#include "ringbuffer.hpp"

#include <thread>
#include <vector>
#include <atomic>
#include <chrono>
#include <random>

using namespace lockfree;

//=============================================================================
// SPSC Throughput Benchmarks
//=============================================================================

template<size_t Capacity>
static void BM_SPSC_Push(benchmark::State& state) {
    SPSCRingBuffer<uint64_t, Capacity> buffer;
    uint64_t value = 0;

    for (auto _ : state) {
        if (!buffer.push(value++)) {
            // Buffer full, pop one
            buffer.pop();
            buffer.push(value++);
        }
    }

    state.SetItemsProcessed(state.iterations());
}

template<size_t Capacity>
static void BM_SPSC_Pop(benchmark::State& state) {
    SPSCRingBuffer<uint64_t, Capacity> buffer;

    // Pre-fill buffer
    for (size_t i = 0; i < Capacity - 1; ++i) {
        buffer.push(i);
    }

    uint64_t refill = Capacity;
    for (auto _ : state) {
        auto val = buffer.pop();
        benchmark::DoNotOptimize(val);
        buffer.push(refill++);
    }

    state.SetItemsProcessed(state.iterations());
}

template<size_t Capacity>
static void BM_SPSC_Throughput(benchmark::State& state) {
    SPSCRingBuffer<uint64_t, Capacity> buffer;
    std::atomic<bool> running{true};
    std::atomic<uint64_t> produced{0};
    std::atomic<uint64_t> consumed{0};

    // Producer thread
    std::thread producer([&]() {
        uint64_t value = 0;
        while (running.load(std::memory_order_relaxed)) {
            if (buffer.push(value++)) {
                produced.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    // Consumer in benchmark thread
    for (auto _ : state) {
        if (buffer.pop().has_value()) {
            consumed.fetch_add(1, std::memory_order_relaxed);
        }
    }

    running.store(false, std::memory_order_relaxed);
    producer.join();

    state.SetItemsProcessed(consumed.load());
    state.counters["produced"] = produced.load();
    state.counters["consumed"] = consumed.load();
}

BENCHMARK(BM_SPSC_Push<1024>);
BENCHMARK(BM_SPSC_Push<4096>);
BENCHMARK(BM_SPSC_Push<16384>);
BENCHMARK(BM_SPSC_Pop<1024>);
BENCHMARK(BM_SPSC_Pop<4096>);
BENCHMARK(BM_SPSC_Pop<16384>);
BENCHMARK(BM_SPSC_Throughput<1024>)->Iterations(1000000);
BENCHMARK(BM_SPSC_Throughput<4096>)->Iterations(1000000);

//=============================================================================
// MPMC Throughput Benchmarks
//=============================================================================

template<size_t Capacity>
static void BM_MPMC_Push(benchmark::State& state) {
    MPMCRingBuffer<uint64_t, Capacity> buffer;
    uint64_t value = 0;

    for (auto _ : state) {
        if (!buffer.push(value++)) {
            buffer.pop();
            buffer.push(value++);
        }
    }

    state.SetItemsProcessed(state.iterations());
}

template<size_t Capacity>
static void BM_MPMC_Pop(benchmark::State& state) {
    MPMCRingBuffer<uint64_t, Capacity> buffer;

    // Pre-fill
    for (size_t i = 0; i < Capacity - 1; ++i) {
        buffer.push(i);
    }

    uint64_t refill = Capacity;
    for (auto _ : state) {
        auto val = buffer.pop();
        benchmark::DoNotOptimize(val);
        buffer.push(refill++);
    }

    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_MPMC_Push<1024>);
BENCHMARK(BM_MPMC_Push<4096>);
BENCHMARK(BM_MPMC_Pop<1024>);
BENCHMARK(BM_MPMC_Pop<4096>);

//=============================================================================
// Multi-threaded Contention Benchmarks
//=============================================================================

template<size_t Capacity>
static void BM_MPMC_Contention(benchmark::State& state) {
    static MPMCRingBuffer<uint64_t, Capacity> buffer;
    const int num_threads = state.range(0);
    const bool is_producer = state.thread_index() < num_threads / 2;

    if (state.thread_index() == 0) {
        // Reset buffer state
        while (buffer.pop().has_value()) {}
    }

    uint64_t value = state.thread_index() * 1000000;
    uint64_t ops = 0;

    for (auto _ : state) {
        if (is_producer) {
            if (buffer.push(value++)) {
                ops++;
            }
        } else {
            if (buffer.pop().has_value()) {
                ops++;
            }
        }
    }

    state.SetItemsProcessed(ops);
}

BENCHMARK(BM_MPMC_Contention<4096>)
    ->Arg(2)->Arg(4)->Arg(8)->Arg(16)
    ->ThreadRange(2, 16)
    ->UseRealTime();

//=============================================================================
// Latency Distribution Benchmarks
//=============================================================================

template<size_t Capacity>
static void BM_SPSC_Latency(benchmark::State& state) {
    SPSCRingBuffer<uint64_t, Capacity> buffer;
    std::vector<double> latencies;
    latencies.reserve(state.max_iterations);

    std::atomic<bool> running{true};
    std::atomic<uint64_t> produced{0};

    // Producer thread
    std::thread producer([&]() {
        uint64_t value = 0;
        while (running.load(std::memory_order_relaxed)) {
            if (buffer.push(value++)) {
                produced.fetch_add(1, std::memory_order_relaxed);
            }
            // Small delay to avoid overwhelming
            for (volatile int i = 0; i < 10; ++i) {}
        }
    });

    for (auto _ : state) {
        auto start = std::chrono::high_resolution_clock::now();

        while (!buffer.pop().has_value()) {
            // Spin
        }

        auto end = std::chrono::high_resolution_clock::now();
        double ns = std::chrono::duration<double, std::nano>(end - start).count();
        latencies.push_back(ns);
    }

    running.store(false, std::memory_order_relaxed);
    producer.join();

    auto stats = LatencyStats::from_samples(latencies);
    state.counters["p50_ns"] = stats.p50_ns;
    state.counters["p95_ns"] = stats.p95_ns;
    state.counters["p99_ns"] = stats.p99_ns;
    state.counters["mean_ns"] = stats.mean_ns;
}

BENCHMARK(BM_SPSC_Latency<4096>)->Iterations(100000);

//=============================================================================
// BoundedMPMCQueue Benchmarks
//=============================================================================

template<size_t Capacity>
static void BM_BoundedMPMC_Push(benchmark::State& state) {
    BoundedMPMCQueue<uint64_t, Capacity> queue;
    uint64_t value = 0;

    for (auto _ : state) {
        if (!queue.try_push(value++)) {
            queue.try_pop();
            queue.try_push(value++);
        }
    }

    state.SetItemsProcessed(state.iterations());
}

template<size_t Capacity>
static void BM_BoundedMPMC_Pop(benchmark::State& state) {
    BoundedMPMCQueue<uint64_t, Capacity> queue;

    for (size_t i = 0; i < Capacity - 1; ++i) {
        queue.try_push(i);
    }

    uint64_t refill = Capacity;
    for (auto _ : state) {
        auto val = queue.try_pop();
        benchmark::DoNotOptimize(val);
        queue.try_push(refill++);
    }

    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_BoundedMPMC_Push<1024>);
BENCHMARK(BM_BoundedMPMC_Push<4096>);
BENCHMARK(BM_BoundedMPMC_Pop<1024>);
BENCHMARK(BM_BoundedMPMC_Pop<4096>);

//=============================================================================
// Memory Ordering Comparison
//=============================================================================

// Compare performance of different memory orderings
static void BM_AtomicLoad_Relaxed(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    for (auto _ : state) {
        auto v = value.load(std::memory_order_relaxed);
        benchmark::DoNotOptimize(v);
    }
}

static void BM_AtomicLoad_Acquire(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    for (auto _ : state) {
        auto v = value.load(std::memory_order_acquire);
        benchmark::DoNotOptimize(v);
    }
}

static void BM_AtomicLoad_SeqCst(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    for (auto _ : state) {
        auto v = value.load(std::memory_order_seq_cst);
        benchmark::DoNotOptimize(v);
    }
}

static void BM_AtomicCAS_Relaxed(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    uint64_t expected = 0;
    for (auto _ : state) {
        value.compare_exchange_weak(expected, expected + 1,
            std::memory_order_relaxed, std::memory_order_relaxed);
        expected = value.load(std::memory_order_relaxed);
        benchmark::DoNotOptimize(expected);
    }
}

static void BM_AtomicCAS_AcqRel(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    uint64_t expected = 0;
    for (auto _ : state) {
        value.compare_exchange_weak(expected, expected + 1,
            std::memory_order_acq_rel, std::memory_order_acquire);
        expected = value.load(std::memory_order_acquire);
        benchmark::DoNotOptimize(expected);
    }
}

static void BM_AtomicCAS_SeqCst(benchmark::State& state) {
    std::atomic<uint64_t> value{0};
    uint64_t expected = 0;
    for (auto _ : state) {
        value.compare_exchange_weak(expected, expected + 1,
            std::memory_order_seq_cst, std::memory_order_seq_cst);
        expected = value.load(std::memory_order_seq_cst);
        benchmark::DoNotOptimize(expected);
    }
}

BENCHMARK(BM_AtomicLoad_Relaxed);
BENCHMARK(BM_AtomicLoad_Acquire);
BENCHMARK(BM_AtomicLoad_SeqCst);
BENCHMARK(BM_AtomicCAS_Relaxed);
BENCHMARK(BM_AtomicCAS_AcqRel);
BENCHMARK(BM_AtomicCAS_SeqCst);

//=============================================================================
// False Sharing Demonstration
//=============================================================================

struct PaddedCounter {
    alignas(64) std::atomic<uint64_t> value{0};
};

struct UnpaddedCounter {
    std::atomic<uint64_t> value{0};
};

static void BM_FalseSharing_Padded(benchmark::State& state) {
    static std::array<PaddedCounter, 8> counters;
    int idx = state.thread_index() % 8;

    for (auto _ : state) {
        counters[idx].value.fetch_add(1, std::memory_order_relaxed);
    }

    state.SetItemsProcessed(state.iterations());
}

static void BM_FalseSharing_Unpadded(benchmark::State& state) {
    static std::array<UnpaddedCounter, 8> counters;
    int idx = state.thread_index() % 8;

    for (auto _ : state) {
        counters[idx].value.fetch_add(1, std::memory_order_relaxed);
    }

    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_FalseSharing_Padded)->Threads(8);
BENCHMARK(BM_FalseSharing_Unpadded)->Threads(8);

BENCHMARK_MAIN();
