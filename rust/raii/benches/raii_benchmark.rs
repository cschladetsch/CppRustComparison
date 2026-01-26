//! Benchmarks for RAII patterns in Rust

use criterion::{black_box, criterion_group, criterion_main, BenchmarkId, Criterion, Throughput};
use raii::{
    ArenaAllocator, FixedPool, ManagedBuffer, MappedFile, ScopeGuard, SharedBuffer, TempFile,
    Transaction,
};
use std::fs::File;
use std::io::Write;
use std::sync::Arc;

//=============================================================================
// Allocation Overhead Benchmarks
//=============================================================================

fn allocation_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("allocation");

    for size in [64, 256, 1024, 4096, 16384, 65536, 262144, 1048576] {
        group.throughput(Throughput::Bytes(size as u64));

        // Raw Box allocation
        group.bench_with_input(BenchmarkId::new("Box", size), &size, |b, &size| {
            b.iter(|| {
                let buf: Box<[u8]> = vec![0u8; size].into_boxed_slice();
                black_box(buf.as_ptr());
            });
        });

        // Vec allocation
        group.bench_with_input(BenchmarkId::new("Vec", size), &size, |b, &size| {
            b.iter(|| {
                let buf = vec![0u8; size];
                black_box(buf.as_ptr());
            });
        });

        // ManagedBuffer (our custom allocation)
        group.bench_with_input(
            BenchmarkId::new("ManagedBuffer", size),
            &size,
            |b, &size| {
                b.iter(|| {
                    let buf = ManagedBuffer::new(size);
                    black_box(buf.as_ptr());
                });
            },
        );

        // Arc (shared ownership)
        group.bench_with_input(BenchmarkId::new("Arc<Vec>", size), &size, |b, &size| {
            b.iter(|| {
                let buf = Arc::new(vec![0u8; size]);
                black_box(buf.as_ptr());
            });
        });

        // SharedBuffer (our wrapper)
        group.bench_with_input(
            BenchmarkId::new("SharedBuffer", size),
            &size,
            |b, &size| {
                b.iter(|| {
                    let buf = SharedBuffer::new(size);
                    black_box(buf.as_ptr());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Pool Allocator Benchmarks
//=============================================================================

fn pool_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("pool");

    // Fixed pool allocation
    group.bench_function("FixedPool_allocate", |b| {
        let pool: FixedPool<64, 1024> = FixedPool::new();
        b.iter(|| {
            let handle = pool.allocate();
            black_box(handle.map(|h| h.as_ptr()));
        });
    });

    // Arena allocation with various sizes
    for size in [16, 64, 256, 1024] {
        group.bench_with_input(BenchmarkId::new("Arena_100_items", size), &size, |b, &size| {
            let arena = ArenaAllocator::new(1024 * 1024); // 1MB arena
            b.iter(|| {
                arena.reset();
                for _ in 0..100 {
                    let ptr = arena.allocate::<[u8; 64]>();
                    black_box(ptr);
                }
            });
        });
    }

    group.finish();
}

//=============================================================================
// Scope Guard Benchmarks
//=============================================================================

fn scope_guard_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("scope_guard");

    group.bench_function("ScopeGuard_drop", |b| {
        let mut cleanup_count = 0u64;
        b.iter(|| {
            let _guard = ScopeGuard::new(|| {
                cleanup_count += 1;
            });
            black_box(&_guard);
        });
        black_box(cleanup_count);
    });

    group.bench_function("ScopeGuard_dismiss", |b| {
        let mut cleanup_count = 0u64;
        b.iter(|| {
            let guard = ScopeGuard::new(|| {
                cleanup_count += 1;
            });
            guard.dismiss();
        });
        black_box(cleanup_count);
    });

    group.finish();
}

//=============================================================================
// Transaction Benchmarks
//=============================================================================

fn transaction_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("transaction");

    group.bench_function("Transaction_commit", |b| {
        let mut commit_count = 0u64;
        let mut rollback_count = 0u64;
        b.iter(|| {
            let tx = Transaction::new(
                || {
                    commit_count += 1;
                },
                || {
                    rollback_count += 1;
                },
            );
            tx.commit();
        });
        black_box(commit_count);
        black_box(rollback_count);
    });

    group.bench_function("Transaction_rollback", |b| {
        let mut commit_count = 0u64;
        let mut rollback_count = 0u64;
        b.iter(|| {
            let _tx = Transaction::new(
                || {
                    commit_count += 1;
                },
                || {
                    rollback_count += 1;
                },
            );
            // No commit - will rollback
        });
        black_box(commit_count);
        black_box(rollback_count);
    });

    group.finish();
}

//=============================================================================
// File Handle Benchmarks
//=============================================================================

fn file_benchmarks(c: &mut Criterion) {
    // Create a test file
    let temp_dir = std::env::temp_dir();
    let test_path = temp_dir.join("rust_bench_test_file.dat");

    {
        let mut file = File::create(&test_path).expect("Failed to create test file");
        let data = vec![b'X'; 1024 * 1024]; // 1MB
        file.write_all(&data).expect("Failed to write test file");
    }

    let mut group = c.benchmark_group("file");

    group.bench_function("File_open_close", |b| {
        b.iter(|| {
            let file = File::open(&test_path);
            black_box(file.ok());
        });
    });

    group.bench_function("MappedFile_map", |b| {
        b.iter(|| {
            let mf = MappedFile::open(&test_path);
            black_box(mf.ok());
        });
    });

    group.bench_function("MappedFile_access", |b| {
        let mf = MappedFile::open(&test_path).expect("Failed to open mapped file");
        b.iter(|| {
            // Access every 4K page
            let data = mf.data();
            let mut sum = 0u64;
            for i in (0..data.len()).step_by(4096) {
                sum += data[i] as u64;
            }
            black_box(sum);
        });
    });

    group.finish();

    // Cleanup
    std::fs::remove_file(&test_path).ok();
}

//=============================================================================
// Panic Safety Cost Benchmarks
//=============================================================================

fn panic_safety_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("panic_safety");

    for size in [64, 256, 1024, 4096] {
        // No panic path
        group.bench_with_input(
            BenchmarkId::new("no_panic", size),
            &size,
            |b, &size| {
                b.iter(|| {
                    // Using catch_unwind to simulate the pattern without actual panics
                    let result = std::panic::catch_unwind(|| {
                        let buf = ManagedBuffer::new(size);
                        black_box(buf.as_ptr());
                    });
                    black_box(result.is_ok());
                });
            },
        );

        // With potential panic (but never panics)
        group.bench_with_input(
            BenchmarkId::new("with_catch_unwind", size),
            &size,
            |b, &size| {
                let should_panic = false;
                b.iter(|| {
                    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                        if should_panic {
                            panic!("test");
                        }
                        let buf = ManagedBuffer::new(size);
                        black_box(buf.as_ptr());
                    }));
                    black_box(result.is_ok());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Multi-Resource Cleanup Benchmarks
//=============================================================================

fn multi_resource_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("multi_resource");

    for count in [1, 2, 4, 8, 16, 32, 64, 128, 256] {
        group.bench_with_input(
            BenchmarkId::new("cleanup", count),
            &count,
            |b, &count| {
                b.iter(|| {
                    let resources: Vec<ManagedBuffer> =
                        (0..count).map(|_| ManagedBuffer::new(256)).collect();
                    black_box(resources.as_ptr());
                    // Resources are dropped here in reverse order
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Move Semantics Benchmarks
//=============================================================================

fn move_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("move_semantics");

    for size in [64, 256, 1024, 4096, 16384, 65536, 262144, 1048576] {
        // Move buffer
        group.bench_with_input(BenchmarkId::new("move_buffer", size), &size, |b, &size| {
            let mut source = ManagedBuffer::new(*size);
            b.iter(|| {
                let dest = std::mem::replace(&mut source, ManagedBuffer::new(0));
                source = dest;
                black_box(source.as_ptr());
            });
        });

        // Clone shared buffer
        group.bench_with_input(
            BenchmarkId::new("clone_shared", size),
            &size,
            |b, &size| {
                let source = SharedBuffer::new(*size);
                b.iter(|| {
                    let copy = source.clone();
                    black_box(copy.as_ptr());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// TempFile Benchmarks
//=============================================================================

fn tempfile_benchmarks(c: &mut Criterion) {
    let mut group = c.benchmark_group("tempfile");

    group.bench_function("create_and_delete", |b| {
        b.iter(|| {
            let tf = TempFile::create("bench");
            black_box(tf.ok().map(|t| t.path().to_path_buf()));
        });
    });

    group.finish();
}

criterion_group!(
    benches,
    allocation_benchmarks,
    pool_benchmarks,
    scope_guard_benchmarks,
    transaction_benchmarks,
    file_benchmarks,
    panic_safety_benchmarks,
    multi_resource_benchmarks,
    move_benchmarks,
    tempfile_benchmarks,
);

criterion_main!(benches);
