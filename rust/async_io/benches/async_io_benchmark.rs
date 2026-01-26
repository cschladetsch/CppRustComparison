//! Benchmarks for async I/O patterns in Rust

use criterion::{black_box, criterion_group, criterion_main, BenchmarkId, Criterion, Throughput};
use async_io::{fan_out_fan_in, BoundedChannel, TaskSpawner, TaskGroup};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use tokio::runtime::Runtime;
use tokio::sync::mpsc;

//=============================================================================
// Task Creation Overhead
//=============================================================================

async fn simple_task(x: i32) -> i32 {
    x + 1
}

fn task_creation_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();

    c.bench_function("task_creation", |b| {
        b.iter(|| {
            rt.block_on(async {
                let result = simple_task(black_box(42)).await;
                black_box(result);
            });
        });
    });
}

//=============================================================================
// Coroutine Suspend/Resume
//=============================================================================

async fn yielding_task(iterations: i32) -> i32 {
    let mut sum = 0;
    for i in 0..iterations {
        sum += i;
        tokio::task::yield_now().await;
    }
    sum
}

fn suspend_resume_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("suspend_resume");

    for iterations in [1, 4, 16, 64, 256, 1024] {
        group.bench_with_input(
            BenchmarkId::new("yield", iterations),
            &iterations,
            |b, &iterations| {
                b.iter(|| {
                    rt.block_on(async {
                        let result = yielding_task(black_box(iterations)).await;
                        black_box(result);
                    });
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Task Chaining (Nested Async)
//=============================================================================

fn chained_task(depth: i32) -> std::pin::Pin<Box<dyn std::future::Future<Output = i32> + Send>> {
    Box::pin(async move {
        if depth <= 0 {
            return 0;
        }
        let result = chained_task(depth - 1).await;
        result + 1
    })
}

fn task_chaining_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("task_chaining");

    for depth in [1, 4, 16, 32, 64] {
        group.bench_with_input(BenchmarkId::new("depth", depth), &depth, |b, &depth| {
            b.iter(|| {
                rt.block_on(async {
                    let result = chained_task(black_box(depth)).await;
                    black_box(result);
                });
            });
        });
    }

    group.finish();
}

//=============================================================================
// Executor/Runtime Throughput
//=============================================================================

fn executor_throughput_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("executor_throughput");

    for num_threads in [1, 2, 4, 8] {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .worker_threads(num_threads)
            .build()
            .unwrap();

        group.bench_with_input(
            BenchmarkId::new("tokio", num_threads),
            &num_threads,
            |b, _| {
                const NUM_TASKS: u64 = 10000;

                b.iter(|| {
                    rt.block_on(async {
                        let completed = Arc::new(AtomicU64::new(0));
                        let mut handles = Vec::with_capacity(NUM_TASKS as usize);

                        for _ in 0..NUM_TASKS {
                            let completed = Arc::clone(&completed);
                            handles.push(tokio::spawn(async move {
                                // Simulate some work
                                let mut x = 0i32;
                                for j in 0..100 {
                                    x = x.wrapping_add(j);
                                }
                                black_box(x);
                                completed.fetch_add(1, Ordering::Relaxed);
                            }));
                        }

                        for handle in handles {
                            let _ = handle.await;
                        }

                        assert_eq!(completed.load(Ordering::Relaxed), NUM_TASKS);
                    });
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Channel Throughput
//=============================================================================

fn channel_throughput_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("channel_throughput");

    for count in [100, 1000, 10000] {
        // tokio mpsc channel
        group.bench_with_input(
            BenchmarkId::new("tokio_mpsc", count),
            &count,
            |b, &count| {
                b.iter(|| {
                    rt.block_on(async {
                        let (tx, mut rx) = mpsc::channel::<i32>(64);

                        let producer = tokio::spawn(async move {
                            for i in 0..count {
                                let _ = tx.send(i).await;
                            }
                        });

                        let consumer = tokio::spawn(async move {
                            let mut sum = 0i64;
                            for _ in 0..count {
                                if let Some(v) = rx.recv().await {
                                    sum += v as i64;
                                }
                            }
                            sum
                        });

                        producer.await.unwrap();
                        let sum = consumer.await.unwrap();
                        black_box(sum);
                    });
                });
            },
        );

        // Our custom bounded channel
        group.bench_with_input(
            BenchmarkId::new("custom_bounded", count),
            &count,
            |b, &count| {
                b.iter(|| {
                    rt.block_on(async {
                        let (tx, rx) = BoundedChannel::<i32>::new(64);

                        let producer = tokio::spawn(async move {
                            for i in 0..count {
                                let _ = tx.send(i).await;
                            }
                        });

                        let consumer = tokio::spawn(async move {
                            let mut sum = 0i64;
                            for _ in 0..count {
                                if let Some(v) = rx.recv().await {
                                    sum += v as i64;
                                }
                            }
                            sum
                        });

                        producer.await.unwrap();
                        let sum = consumer.await.unwrap();
                        black_box(sum);
                    });
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Concurrent Request Handling
//=============================================================================

async fn handle_request(request_id: i32) -> i32 {
    let mut result = request_id;
    for i in 0..10 {
        result = (result.wrapping_mul(31)) ^ i;
        tokio::task::yield_now().await;
    }
    result
}

fn concurrent_requests_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("concurrent_requests");

    for (num_requests, num_threads) in [(100, 1), (100, 4), (1000, 1), (1000, 4), (1000, 8)] {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .worker_threads(num_threads)
            .build()
            .unwrap();

        group.bench_with_input(
            BenchmarkId::new(format!("req_{}_threads_{}", num_requests, num_threads), num_requests),
            &num_requests,
            |b, &num_requests| {
                b.iter(|| {
                    rt.block_on(async {
                        let mut handles = Vec::with_capacity(num_requests);

                        for i in 0..num_requests as i32 {
                            handles.push(tokio::spawn(handle_request(i)));
                        }

                        for handle in handles {
                            let result = handle.await.unwrap();
                            black_box(result);
                        }
                    });
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Memory Per Task
//=============================================================================

fn task_memory_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();

    c.bench_function("task_memory_overhead", |b| {
        b.iter(|| {
            rt.block_on(async {
                let mut handles = Vec::with_capacity(1000);

                for _ in 0..1000 {
                    handles.push(tokio::spawn(async {}));
                }

                for handle in handles {
                    let _ = handle.await;
                }
            });
        });
    });
}

//=============================================================================
// Fan-out / Fan-in Pattern
//=============================================================================

fn fan_out_fan_in_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("fan_out_fan_in");

    for (items, workers) in [(100, 4), (1000, 4), (1000, 8)] {
        group.bench_with_input(
            BenchmarkId::new(format!("items_{}_workers_{}", items, workers), items),
            &items,
            |b, &items| {
                b.iter(|| {
                    rt.block_on(async {
                        let inputs: Vec<i32> = (0..items).collect();
                        let results = fan_out_fan_in(inputs, workers, |x| async move { x * 2 }).await;
                        black_box(results);
                    });
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Task Group
//=============================================================================

fn task_group_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("task_group");

    for count in [10, 100, 1000] {
        group.bench_with_input(BenchmarkId::new("spawn_join", count), &count, |b, &count| {
            b.iter(|| {
                rt.block_on(async {
                    let mut group = TaskGroup::<i32>::new();

                    for i in 0..count {
                        group.spawn(async move { i * 2 });
                    }

                    let results = group.join_all().await;
                    black_box(results);
                });
            });
        });
    }

    group.finish();
}

//=============================================================================
// Scheduler Overhead Comparison
//=============================================================================

fn scheduler_overhead_benchmark(c: &mut Criterion) {
    let rt = Runtime::new().unwrap();
    let mut group = c.benchmark_group("scheduler_overhead");

    const NUM_TASKS: i32 = 1000;

    // No scheduler (sequential)
    group.bench_function("no_scheduler", |b| {
        b.iter(|| {
            rt.block_on(async {
                let mut sum = 0;
                for i in 0..NUM_TASKS {
                    sum += simple_task(i).await;
                }
                black_box(sum);
            });
        });
    });

    // With tokio spawn
    group.bench_function("with_tokio_spawn", |b| {
        b.iter(|| {
            rt.block_on(async {
                let mut handles = Vec::with_capacity(NUM_TASKS as usize);

                for i in 0..NUM_TASKS {
                    handles.push(tokio::spawn(simple_task(i)));
                }

                let mut sum = 0;
                for handle in handles {
                    sum += handle.await.unwrap();
                }
                black_box(sum);
            });
        });
    });

    // With TaskSpawner
    group.bench_function("with_task_spawner", |b| {
        b.iter(|| {
            rt.block_on(async {
                let spawner = TaskSpawner::new();
                let mut handles = Vec::with_capacity(NUM_TASKS as usize);

                for i in 0..NUM_TASKS {
                    handles.push(spawner.spawn(simple_task(i)));
                }

                let mut sum = 0;
                for handle in handles {
                    sum += handle.await.unwrap();
                }
                black_box(sum);
            });
        });
    });

    group.finish();
}

//=============================================================================
// Tokio Runtime Comparison
//=============================================================================

fn runtime_comparison_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("runtime_comparison");

    const NUM_TASKS: i32 = 1000;

    // Current-thread runtime
    group.bench_function("current_thread", |b| {
        let rt = tokio::runtime::Builder::new_current_thread()
            .build()
            .unwrap();

        b.iter(|| {
            rt.block_on(async {
                let mut sum = 0;
                for i in 0..NUM_TASKS {
                    sum += simple_task(i).await;
                }
                black_box(sum);
            });
        });
    });

    // Multi-thread runtime
    group.bench_function("multi_thread_4", |b| {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .worker_threads(4)
            .build()
            .unwrap();

        b.iter(|| {
            rt.block_on(async {
                let mut handles = Vec::with_capacity(NUM_TASKS as usize);
                for i in 0..NUM_TASKS {
                    handles.push(tokio::spawn(simple_task(i)));
                }

                let mut sum = 0;
                for handle in handles {
                    sum += handle.await.unwrap();
                }
                black_box(sum);
            });
        });
    });

    group.finish();
}

criterion_group!(
    benches,
    task_creation_benchmark,
    suspend_resume_benchmark,
    task_chaining_benchmark,
    executor_throughput_benchmark,
    channel_throughput_benchmark,
    concurrent_requests_benchmark,
    task_memory_benchmark,
    fan_out_fan_in_benchmark,
    task_group_benchmark,
    scheduler_overhead_benchmark,
    runtime_comparison_benchmark,
);

criterion_main!(benches);
