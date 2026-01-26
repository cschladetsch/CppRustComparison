#include <benchmark/benchmark.h>
#include "resource_manager.hpp"
#include "memory_pool.hpp"
#include "file_handle.hpp"

#include <vector>
#include <memory>
#include <random>
#include <filesystem>
#include <fstream>

using namespace raii;

//=============================================================================
// Allocation Overhead Benchmarks
//=============================================================================

// Benchmark raw new/delete
static void BM_RawAllocation(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        void* ptr = operator new(size);
        benchmark::DoNotOptimize(ptr);
        operator delete(ptr);
    }
    state.SetBytesProcessed(state.iterations() * size);
    state.SetItemsProcessed(state.iterations());
}

// Benchmark ManagedBuffer (unique_ptr-like RAII wrapper)
static void BM_ManagedBuffer(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        ManagedBuffer buf(size);
        benchmark::DoNotOptimize(buf.data());
    }
    state.SetBytesProcessed(state.iterations() * size);
    state.SetItemsProcessed(state.iterations());
}

// Benchmark std::unique_ptr
static void BM_UniquePtr(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        auto ptr = std::make_unique<std::byte[]>(size);
        benchmark::DoNotOptimize(ptr.get());
    }
    state.SetBytesProcessed(state.iterations() * size);
    state.SetItemsProcessed(state.iterations());
}

// Benchmark std::shared_ptr
static void BM_SharedPtr(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        auto ptr = std::make_shared<std::byte[]>(size);
        benchmark::DoNotOptimize(ptr.get());
    }
    state.SetBytesProcessed(state.iterations() * size);
    state.SetItemsProcessed(state.iterations());
}

// Benchmark SharedBuffer (our wrapper)
static void BM_SharedBuffer(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        SharedBuffer buf(size);
        benchmark::DoNotOptimize(buf.data());
    }
    state.SetBytesProcessed(state.iterations() * size);
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_RawAllocation)->RangeMultiplier(4)->Range(64, 1 << 20);
BENCHMARK(BM_ManagedBuffer)->RangeMultiplier(4)->Range(64, 1 << 20);
BENCHMARK(BM_UniquePtr)->RangeMultiplier(4)->Range(64, 1 << 20);
BENCHMARK(BM_SharedPtr)->RangeMultiplier(4)->Range(64, 1 << 20);
BENCHMARK(BM_SharedBuffer)->RangeMultiplier(4)->Range(64, 1 << 20);

//=============================================================================
// Pool Allocator Benchmarks
//=============================================================================

static void BM_FixedPoolAllocation(benchmark::State& state) {
    FixedPool<64, 1024> pool;
    for (auto _ : state) {
        auto handle = pool.allocate();
        benchmark::DoNotOptimize(handle.get());
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_ArenaAllocation(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    ArenaAllocator arena(1024 * 1024); // 1MB arena

    for (auto _ : state) {
        state.PauseTiming();
        arena.reset();
        state.ResumeTiming();

        // Allocate multiple objects
        for (int i = 0; i < 100; ++i) {
            void* ptr = arena.allocate(size);
            benchmark::DoNotOptimize(ptr);
        }
    }
    state.SetBytesProcessed(state.iterations() * size * 100);
    state.SetItemsProcessed(state.iterations() * 100);
}

BENCHMARK(BM_FixedPoolAllocation);
BENCHMARK(BM_ArenaAllocation)->RangeMultiplier(4)->Range(16, 1024);

//=============================================================================
// Scope Guard / Transaction Benchmarks
//=============================================================================

static void BM_ScopeGuard(benchmark::State& state) {
    int cleanup_count = 0;
    for (auto _ : state) {
        {
            auto guard = make_scope_guard([&]() {
                ++cleanup_count;
            });
            benchmark::DoNotOptimize(&guard);
        }
    }
    benchmark::DoNotOptimize(cleanup_count);
}

static void BM_Transaction_Commit(benchmark::State& state) {
    int commit_count = 0;
    int rollback_count = 0;
    for (auto _ : state) {
        {
            auto tx = make_transaction(
                [&]() { ++commit_count; },
                [&]() { ++rollback_count; }
            );
            tx.commit();
        }
    }
    benchmark::DoNotOptimize(commit_count);
    benchmark::DoNotOptimize(rollback_count);
}

static void BM_Transaction_Rollback(benchmark::State& state) {
    int commit_count = 0;
    int rollback_count = 0;
    for (auto _ : state) {
        {
            auto tx = make_transaction(
                [&]() { ++commit_count; },
                [&]() { ++rollback_count; }
            );
            // No commit - will rollback
        }
    }
    benchmark::DoNotOptimize(commit_count);
    benchmark::DoNotOptimize(rollback_count);
}

BENCHMARK(BM_ScopeGuard);
BENCHMARK(BM_Transaction_Commit);
BENCHMARK(BM_Transaction_Rollback);

//=============================================================================
// File Handle Benchmarks
//=============================================================================

class FileFixture : public benchmark::Fixture {
public:
    void SetUp(const benchmark::State& state) override {
        // Create test file
        temp_path_ = std::filesystem::temp_directory_path() / "bench_test_file.dat";
        std::ofstream ofs(temp_path_, std::ios::binary);
        std::vector<char> data(1024 * 1024, 'X'); // 1MB
        ofs.write(data.data(), data.size());
    }

    void TearDown(const benchmark::State& state) override {
        std::error_code ec;
        std::filesystem::remove(temp_path_, ec);
    }

    std::filesystem::path temp_path_;
};

BENCHMARK_DEFINE_F(FileFixture, BM_FileHandle_OpenClose)(benchmark::State& state) {
    for (auto _ : state) {
        auto result = FileHandle::open_read(temp_path_);
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK_DEFINE_F(FileFixture, BM_MappedFile_Map)(benchmark::State& state) {
    for (auto _ : state) {
        auto result = MappedFile::open(temp_path_);
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK_DEFINE_F(FileFixture, BM_MappedFile_Access)(benchmark::State& state) {
    auto mf = MappedFile::open(temp_path_);
    if (!mf) {
        state.SkipWithError("Failed to open mapped file");
        return;
    }

    for (auto _ : state) {
        // Access every 4K page
        size_t sum = 0;
        auto span = mf->span();
        for (size_t i = 0; i < span.size(); i += 4096) {
            sum += static_cast<size_t>(span[i]);
        }
        benchmark::DoNotOptimize(sum);
    }
    state.SetBytesProcessed(state.iterations() * mf->size());
}

BENCHMARK_REGISTER_F(FileFixture, BM_FileHandle_OpenClose);
BENCHMARK_REGISTER_F(FileFixture, BM_MappedFile_Map);
BENCHMARK_REGISTER_F(FileFixture, BM_MappedFile_Access);

//=============================================================================
// Exception Safety Cost Benchmark
//=============================================================================

static void BM_ExceptionPath_NoException(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    for (auto _ : state) {
        try {
            ManagedBuffer buf(size);
            benchmark::DoNotOptimize(buf.data());
        } catch (...) {
            // Never happens
        }
    }
    state.SetBytesProcessed(state.iterations() * size);
}

static void BM_ExceptionPath_WithTryCatch(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    volatile bool should_throw = false;

    for (auto _ : state) {
        try {
            if (should_throw) {
                throw std::runtime_error("test");
            }
            ManagedBuffer buf(size);
            benchmark::DoNotOptimize(buf.data());
        } catch (const std::exception& e) {
            benchmark::DoNotOptimize(e.what());
        }
    }
    state.SetBytesProcessed(state.iterations() * size);
}

BENCHMARK(BM_ExceptionPath_NoException)->RangeMultiplier(4)->Range(64, 4096);
BENCHMARK(BM_ExceptionPath_WithTryCatch)->RangeMultiplier(4)->Range(64, 4096);

//=============================================================================
// Multi-Resource Cleanup Timing
//=============================================================================

static void BM_MultiResourceCleanup(benchmark::State& state) {
    const int resource_count = static_cast<int>(state.range(0));

    for (auto _ : state) {
        std::vector<ManagedBuffer> resources;
        resources.reserve(resource_count);

        for (int i = 0; i < resource_count; ++i) {
            resources.emplace_back(256);
        }

        // Resources are cleaned up here in reverse order
        benchmark::DoNotOptimize(resources.data());
    }
    state.SetItemsProcessed(state.iterations() * resource_count);
}

BENCHMARK(BM_MultiResourceCleanup)->RangeMultiplier(2)->Range(1, 256);

//=============================================================================
// Move Semantics Benchmark
//=============================================================================

static void BM_MoveBuffer(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    ManagedBuffer source(size);

    for (auto _ : state) {
        ManagedBuffer dest = std::move(source);
        source = std::move(dest);
        benchmark::DoNotOptimize(source.data());
    }
}

static void BM_CopySharedBuffer(benchmark::State& state) {
    const size_t size = static_cast<size_t>(state.range(0));
    SharedBuffer source(size);

    for (auto _ : state) {
        SharedBuffer copy = source;
        benchmark::DoNotOptimize(copy.data());
    }
}

BENCHMARK(BM_MoveBuffer)->RangeMultiplier(4)->Range(64, 1 << 20);
BENCHMARK(BM_CopySharedBuffer)->RangeMultiplier(4)->Range(64, 1 << 20);

BENCHMARK_MAIN();
