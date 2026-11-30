# C++ vs Rust Performance Comparison Suite

📖 [Docs & diagrams](https://cschladetsch.github.io/CppRustComparison/)


A rigorous, measurement-based comparison of fundamental systems programming patterns in C++23 and Rust (stable).

See full [article](https://github.com/cschladetsch/CppRustComparison/blob/master/Article.md). 

## Patterns Compared

| Pattern | C++ Approach | Rust Approach |
|---------|--------------|---------------|
| RAII Resource Management | Smart pointers, RAII guards | Drop trait, ownership |
| Lock-Free Ring Buffer | std::atomic | crossbeam/std::sync::atomic |
| Async I/O Pipeline | C++20 coroutines | tokio |
| Zero-Copy String Processing | string_view, SSO | &str slices, Cow |

## Project Structure

```
├── cpp/
│   ├── CMakeLists.txt          # Top-level CMake config
│   ├── raii/                   # RAII pattern
│   ├── ringbuffer/             # Lock-free ring buffer
│   ├── async_io/               # Async I/O pipeline
│   └── string_processing/      # Zero-copy strings
├── rust/
│   ├── Cargo.toml              # Workspace config
│   ├── raii/                   # RAII pattern
│   ├── ringbuffer/             # Lock-free ring buffer
│   ├── async_io/               # Async I/O pipeline
│   └── string_processing/      # Zero-copy strings
├── results/                    # Benchmark results
├── scripts/
│   ├── run_benchmarks.py       # Main runner
│   └── generate_report.py      # Report generator
└── README.md
```

## Results

One run on 30 November 2026: 4-core Intel Xeon @ 2.30 GHz (shared cloud VM), Ubuntu 24.04, g++ 13.3 `-O3 -march=native`, rustc 1.97 release. C++ uses Google Benchmark; Rust uses Criterion (1 s warm-up, 2 s measurement). Times are per operation; lower is better.

| Benchmark | C++ | Rust |
|-----------|----:|-----:|
| SPSC ring buffer push (capacity 1024) | 0.97 ns | 1.38 ns |
| SPSC ring buffer pop (capacity 4096) | 1.04 ns | 1.68 ns |
| SPSC push+pop throughput (4096) | 13.4 ns | 24.7 ns |
| SPSC cross-thread round trip (4096) | 138 ns | 237 ns |
| MPMC queue push (4096) | 16.0 ns | 15.9 ns |
| MPMC queue pop (4096) | 10.9 ns | 10.4 ns |
| Atomic CAS, sequentially consistent | 8.6 ns | 9.1 ns |
| Move a 1 KiB owned buffer | 2.35 ns | 1.36 ns |
| Fixed-size pool allocate | 14.4 ns | 33.5 ns |
| Arena: 100 allocations of 64 B | 321 ns | 826 ns |
| Clean up 64 RAII resources | 2.78 µs | 4.31 µs |
| Zero-copy split, 1024 fields | 6.24 µs | 9.36 µs |
| Zero-copy CSV parse, 10,000 rows | 0.47 ms | 1.79 ms |
| Allocating CSV parse, 10,000 rows | 5.59 ms | 7.78 ms |
| Intern 10,000 strings | 86 µs | 891 µs |
| Find all matches, 10,000 | 118 µs | 366 µs |
| JSON path lookup | 73 ns | 342 ns |
| Create a task / future | 14.9 ns | 55.3 ns |

What this shows, and what it does not:

- The lock-free primitives (MPMC queue, atomics) are within noise of each other, as you would expect from the same hardware instructions.
- Single-threaded SPSC and allocator-heavy paths favour C++ by 1.5–2.5×. Moves favour Rust.
- The larger gaps (interning, CSV, JSON path) are more likely differences between the two implementations than between the languages. The workloads mirror each other by name and shape but have not been audited line by line, so treat those rows as a prompt for investigation, not a verdict.
- This is one run on a shared VM. Run `python scripts/run_benchmarks.py --all` on quiet hardware before quoting any number.

## Requirements

### C++
- CMake 3.20+
- GCC 13+ or Clang 17+ (C++23: `std::expected`)
- Google Benchmark
- Valgrind (memory profiling)
- perf (Linux profiling)

### Rust
- Rust 1.75+ (stable)
- Cargo

### Analysis Tools
- Python 3.10+
- matplotlib, pandas, numpy

## Building

### C++
```bash
cd cpp
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### Rust
```bash
cd rust
cargo build --release
```

## Running Benchmarks

```bash
# Run all benchmarks
python scripts/run_benchmarks.py --all

# Run specific pattern
python scripts/run_benchmarks.py --pattern ringbuffer

# Generate comparison report
python scripts/generate_report.py
```

## Methodology

1. **Warm-up**: Each benchmark runs warm-up iterations to stabilize caches
2. **Statistical rigor**: Multiple samples, outlier detection, confidence intervals
3. **Fair comparison**: Same hardware, same workloads, same measurement methodology
4. **Idiomatic code**: Each implementation follows language best practices

## Hardware Specification

Benchmarks should be run on consistent hardware. Results include:
- CPU model, cache sizes
- RAM speed
- OS/kernel version
- Compiler versions

## License

MIT
