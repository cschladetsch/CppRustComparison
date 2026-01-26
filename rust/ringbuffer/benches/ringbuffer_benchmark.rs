//! Benchmarks for lock-free ring buffers in Rust

use criterion::{
    black_box, criterion_group, criterion_main, BenchmarkId, Criterion, Throughput,
};
use crossbeam::queue::ArrayQueue;
use ringbuffer::{LatencyStats, MpmcRingBuffer, SpscRingBuffer};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::Arc;
use std::thread;
use std::time::Instant;

//=============================================================================
// SPSC Throughput Benchmarks
//=============================================================================

fn spsc_push_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("spsc_push");

    for capacity in [1024usize, 4096, 16384] {
        group.throughput(Throughput::Elements(1));

        match capacity {
            1024 => {
                group.bench_function(BenchmarkId::new("custom", capacity), |b| {
                    let buffer: SpscRingBuffer<u64, 1024> = SpscRingBuffer::new();
                    let mut value = 0u64;
                    b.iter(|| {
                        if !buffer.push(value) {
                            buffer.pop();
                            buffer.push(value);
                        }
                        value += 1;
                    });
                });
            }
            4096 => {
                group.bench_function(BenchmarkId::new("custom", capacity), |b| {
                    let buffer: SpscRingBuffer<u64, 4096> = SpscRingBuffer::new();
                    let mut value = 0u64;
                    b.iter(|| {
                        if !buffer.push(value) {
                            buffer.pop();
                            buffer.push(value);
                        }
                        value += 1;
                    });
                });
            }
            16384 => {
                group.bench_function(BenchmarkId::new("custom", capacity), |b| {
                    let buffer: SpscRingBuffer<u64, 16384> = SpscRingBuffer::new();
                    let mut value = 0u64;
                    b.iter(|| {
                        if !buffer.push(value) {
                            buffer.pop();
                            buffer.push(value);
                        }
                        value += 1;
                    });
                });
            }
            _ => {}
        }
    }

    group.finish();
}

fn spsc_pop_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("spsc_pop");

    group.bench_function(BenchmarkId::new("custom", 4096), |b| {
        let buffer: SpscRingBuffer<u64, 4096> = SpscRingBuffer::new();

        // Pre-fill
        for i in 0..4095 {
            buffer.push(i);
        }

        let mut refill = 4096u64;
        b.iter(|| {
            let val = buffer.pop();
            black_box(val);
            buffer.push(refill);
            refill += 1;
        });
    });

    group.finish();
}

fn spsc_throughput_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("spsc_throughput");

    group.bench_function("custom_4096", |b| {
        let buffer = Arc::new(SpscRingBuffer::<u64, 4096>::new());
        let buffer_producer = Arc::clone(&buffer);

        let running = Arc::new(AtomicBool::new(true));
        let running_producer = Arc::clone(&running);

        let produced = Arc::new(AtomicU64::new(0));
        let produced_clone = Arc::clone(&produced);

        let producer = thread::spawn(move || {
            let mut value = 0u64;
            while running_producer.load(Ordering::Relaxed) {
                if buffer_producer.push(value) {
                    produced_clone.fetch_add(1, Ordering::Relaxed);
                    value += 1;
                }
            }
        });

        let consumed = Arc::new(AtomicU64::new(0));
        let consumed_clone = Arc::clone(&consumed);

        b.iter(|| {
            if buffer.pop().is_some() {
                consumed_clone.fetch_add(1, Ordering::Relaxed);
            }
        });

        running.store(false, Ordering::Relaxed);
        producer.join().unwrap();

        black_box((produced.load(Ordering::Relaxed), consumed.load(Ordering::Relaxed)));
    });

    group.finish();
}

//=============================================================================
// MPMC Throughput Benchmarks
//=============================================================================

fn mpmc_push_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("mpmc_push");

    group.bench_function(BenchmarkId::new("custom", 4096), |b| {
        let buffer: MpmcRingBuffer<u64, 4096> = MpmcRingBuffer::new();
        let mut value = 0u64;
        b.iter(|| {
            if !buffer.push(value) {
                buffer.pop();
                buffer.push(value);
            }
            value += 1;
        });
    });

    // Compare with crossbeam's ArrayQueue
    group.bench_function(BenchmarkId::new("crossbeam", 4096), |b| {
        let buffer = ArrayQueue::<u64>::new(4096);
        let mut value = 0u64;
        b.iter(|| {
            if buffer.push(value).is_err() {
                buffer.pop();
                let _ = buffer.push(value);
            }
            value += 1;
        });
    });

    group.finish();
}

fn mpmc_pop_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("mpmc_pop");

    group.bench_function(BenchmarkId::new("custom", 4096), |b| {
        let buffer: MpmcRingBuffer<u64, 4096> = MpmcRingBuffer::new();

        for i in 0..4095 {
            buffer.push(i);
        }

        let mut refill = 4096u64;
        b.iter(|| {
            let val = buffer.pop();
            black_box(val);
            buffer.push(refill);
            refill += 1;
        });
    });

    group.bench_function(BenchmarkId::new("crossbeam", 4096), |b| {
        let buffer = ArrayQueue::<u64>::new(4096);

        for i in 0..4095 {
            let _ = buffer.push(i);
        }

        let mut refill = 4096u64;
        b.iter(|| {
            let val = buffer.pop();
            black_box(val);
            let _ = buffer.push(refill);
            refill += 1;
        });
    });

    group.finish();
}

//=============================================================================
// Multi-threaded Contention Benchmarks
//=============================================================================

fn mpmc_contention_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("mpmc_contention");

    for num_threads in [2, 4, 8] {
        group.bench_function(BenchmarkId::new("custom", num_threads), |b| {
            let buffer = Arc::new(MpmcRingBuffer::<u64, 4096>::new());
            let running = Arc::new(AtomicBool::new(true));
            let ops = Arc::new(AtomicU64::new(0));

            let mut handles = vec![];

            // Start worker threads
            for i in 0..num_threads {
                let buffer = Arc::clone(&buffer);
                let running = Arc::clone(&running);
                let ops = Arc::clone(&ops);
                let is_producer = i < num_threads / 2;

                handles.push(thread::spawn(move || {
                    let mut value = (i as u64) * 1_000_000;
                    while running.load(Ordering::Relaxed) {
                        if is_producer {
                            if buffer.push(value) {
                                ops.fetch_add(1, Ordering::Relaxed);
                                value += 1;
                            }
                        } else if buffer.pop().is_some() {
                            ops.fetch_add(1, Ordering::Relaxed);
                        }
                    }
                }));
            }

            b.iter(|| {
                thread::sleep(std::time::Duration::from_micros(100));
            });

            running.store(false, Ordering::Relaxed);
            for h in handles {
                h.join().unwrap();
            }

            black_box(ops.load(Ordering::Relaxed));
        });

        group.bench_function(BenchmarkId::new("crossbeam", num_threads), |b| {
            let buffer = Arc::new(ArrayQueue::<u64>::new(4096));
            let running = Arc::new(AtomicBool::new(true));
            let ops = Arc::new(AtomicU64::new(0));

            let mut handles = vec![];

            for i in 0..num_threads {
                let buffer = Arc::clone(&buffer);
                let running = Arc::clone(&running);
                let ops = Arc::clone(&ops);
                let is_producer = i < num_threads / 2;

                handles.push(thread::spawn(move || {
                    let mut value = (i as u64) * 1_000_000;
                    while running.load(Ordering::Relaxed) {
                        if is_producer {
                            if buffer.push(value).is_ok() {
                                ops.fetch_add(1, Ordering::Relaxed);
                                value += 1;
                            }
                        } else if buffer.pop().is_some() {
                            ops.fetch_add(1, Ordering::Relaxed);
                        }
                    }
                }));
            }

            b.iter(|| {
                thread::sleep(std::time::Duration::from_micros(100));
            });

            running.store(false, Ordering::Relaxed);
            for h in handles {
                h.join().unwrap();
            }

            black_box(ops.load(Ordering::Relaxed));
        });
    }

    group.finish();
}

//=============================================================================
// Latency Distribution Benchmarks
//=============================================================================

fn spsc_latency_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("spsc_latency");

    group.bench_function("custom_4096", |b| {
        let buffer = Arc::new(SpscRingBuffer::<u64, 4096>::new());
        let buffer_producer = Arc::clone(&buffer);

        let running = Arc::new(AtomicBool::new(true));
        let running_producer = Arc::clone(&running);

        let producer = thread::spawn(move || {
            let mut value = 0u64;
            while running_producer.load(Ordering::Relaxed) {
                if buffer_producer.push(value) {
                    value += 1;
                }
                // Small delay to avoid overwhelming
                for _ in 0..10 {
                    std::hint::spin_loop();
                }
            }
        });

        let mut latencies = Vec::with_capacity(10000);

        b.iter(|| {
            let start = Instant::now();

            while buffer.pop().is_none() {
                // Spin
            }

            let elapsed = start.elapsed().as_nanos() as f64;
            latencies.push(elapsed);
        });

        running.store(false, Ordering::Relaxed);
        producer.join().unwrap();

        let stats = LatencyStats::from_samples(&mut latencies);
        black_box(stats);
    });

    group.finish();
}

//=============================================================================
// Memory Ordering Comparison
//=============================================================================

fn atomic_ordering_benchmarks(c: &mut Criterion) {
    use std::sync::atomic::AtomicU64;

    let mut group = c.benchmark_group("atomic_ordering");

    group.bench_function("load_relaxed", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let v = value.load(Ordering::Relaxed);
            black_box(v);
        });
    });

    group.bench_function("load_acquire", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let v = value.load(Ordering::Acquire);
            black_box(v);
        });
    });

    group.bench_function("load_seqcst", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let v = value.load(Ordering::SeqCst);
            black_box(v);
        });
    });

    group.bench_function("cas_relaxed", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let mut expected = value.load(Ordering::Relaxed);
            let _ = value.compare_exchange_weak(
                expected,
                expected + 1,
                Ordering::Relaxed,
                Ordering::Relaxed,
            );
            expected = value.load(Ordering::Relaxed);
            black_box(expected);
        });
    });

    group.bench_function("cas_acqrel", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let mut expected = value.load(Ordering::Acquire);
            let _ = value.compare_exchange_weak(
                expected,
                expected + 1,
                Ordering::AcqRel,
                Ordering::Acquire,
            );
            expected = value.load(Ordering::Acquire);
            black_box(expected);
        });
    });

    group.bench_function("cas_seqcst", |b| {
        let value = AtomicU64::new(0);
        b.iter(|| {
            let mut expected = value.load(Ordering::SeqCst);
            let _ = value.compare_exchange_weak(
                expected,
                expected + 1,
                Ordering::SeqCst,
                Ordering::SeqCst,
            );
            expected = value.load(Ordering::SeqCst);
            black_box(expected);
        });
    });

    group.finish();
}

//=============================================================================
// False Sharing Demonstration
//=============================================================================

fn false_sharing_benchmark(c: &mut Criterion) {
    use std::sync::atomic::AtomicU64;

    #[repr(align(64))]
    struct PaddedCounter(AtomicU64);

    struct UnpaddedCounter(AtomicU64);

    let mut group = c.benchmark_group("false_sharing");

    group.bench_function("padded_8threads", |b| {
        let counters: [PaddedCounter; 8] = std::array::from_fn(|_| PaddedCounter(AtomicU64::new(0)));
        let counters = Arc::new(counters);

        b.iter(|| {
            let mut handles = vec![];
            for i in 0..8 {
                let counters = Arc::clone(&counters);
                handles.push(thread::spawn(move || {
                    for _ in 0..1000 {
                        counters[i].0.fetch_add(1, Ordering::Relaxed);
                    }
                }));
            }
            for h in handles {
                h.join().unwrap();
            }
        });
    });

    group.bench_function("unpadded_8threads", |b| {
        let counters: [UnpaddedCounter; 8] =
            std::array::from_fn(|_| UnpaddedCounter(AtomicU64::new(0)));
        let counters = Arc::new(counters);

        b.iter(|| {
            let mut handles = vec![];
            for i in 0..8 {
                let counters = Arc::clone(&counters);
                handles.push(thread::spawn(move || {
                    for _ in 0..1000 {
                        counters[i].0.fetch_add(1, Ordering::Relaxed);
                    }
                }));
            }
            for h in handles {
                h.join().unwrap();
            }
        });
    });

    group.finish();
}

criterion_group!(
    benches,
    spsc_push_benchmarks,
    spsc_pop_benchmarks,
    spsc_throughput_benchmark,
    mpmc_push_benchmarks,
    mpmc_pop_benchmarks,
    mpmc_contention_benchmark,
    spsc_latency_benchmark,
    atomic_ordering_benchmarks,
    false_sharing_benchmark,
);

criterion_main!(benches);
