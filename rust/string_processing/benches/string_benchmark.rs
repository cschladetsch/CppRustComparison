//! Benchmarks for zero-copy string processing in Rust

use criterion::{black_box, criterion_group, criterion_main, BenchmarkId, Criterion, Throughput};
use rand::Rng;
use std::borrow::Cow;
use string_processing::*;

// Generate test data
fn generate_csv_data(rows: usize, cols: usize) -> String {
    let mut data = String::new();
    for r in 0..rows {
        for c in 0..cols {
            if c > 0 {
                data.push(',');
            }
            data.push_str(&format!("field_{}_{}", r, c));
        }
        data.push('\n');
    }
    data
}

fn generate_random_string(len: usize) -> String {
    const CHARSET: &[u8] = b"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    let mut rng = rand::thread_rng();
    (0..len)
        .map(|_| CHARSET[rng.gen_range(0..CHARSET.len())] as char)
        .collect()
}

//=============================================================================
// String Clone vs Reference Benchmarks
//=============================================================================

fn string_clone_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("string_clone_vs_ref");

    for size in [16, 256, 4096, 65536, 1048576] {
        let source = generate_random_string(size);

        group.throughput(Throughput::Bytes(size as u64));

        group.bench_with_input(BenchmarkId::new("clone", size), &source, |b, source| {
            b.iter(|| {
                let copy = source.clone();
                black_box(copy.as_ptr());
            });
        });

        group.bench_with_input(BenchmarkId::new("reference", size), &source, |b, source| {
            b.iter(|| {
                let view: &str = source;
                black_box(view.as_ptr());
            });
        });
    }

    group.finish();
}

//=============================================================================
// Cow (Copy-on-Write) Benchmarks
//=============================================================================

fn cow_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("cow");

    let source = generate_random_string(1000);

    group.bench_function("borrowed_no_modify", |b| {
        b.iter(|| {
            let cow: Cow<str> = Cow::Borrowed(&source);
            black_box(cow.as_ptr());
        });
    });

    group.bench_function("borrowed_then_modify", |b| {
        b.iter(|| {
            let mut cow: Cow<str> = Cow::Borrowed(&source);
            cow.to_mut().push_str("!");
            black_box(cow.as_ptr());
        });
    });

    group.bench_function("owned", |b| {
        b.iter(|| {
            let cow: Cow<str> = Cow::Owned(source.clone());
            black_box(cow.as_ptr());
        });
    });

    group.finish();
}

//=============================================================================
// Split Benchmarks
//=============================================================================

fn split_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("split");

    for count in [4, 64, 256, 1024] {
        let data: String = (0..count).map(|i| format!("part{}", i)).collect::<Vec<_>>().join(",");

        group.throughput(Throughput::Elements(count as u64));

        group.bench_with_input(
            BenchmarkId::new("zero_copy", count),
            &data,
            |b, data| {
                b.iter(|| {
                    let count = split(data, ',').count();
                    black_box(count);
                });
            },
        );

        group.bench_with_input(
            BenchmarkId::new("std_split", count),
            &data,
            |b, data| {
                b.iter(|| {
                    let count = data.split(',').count();
                    black_box(count);
                });
            },
        );

        group.bench_with_input(
            BenchmarkId::new("collect_vec", count),
            &data,
            |b, data| {
                b.iter(|| {
                    let parts: Vec<&str> = data.split(',').collect();
                    black_box(parts.len());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// CSV Parsing Benchmarks
//=============================================================================

fn csv_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("csv_parse");

    for rows in [10, 100, 1000, 10000] {
        let csv_data = generate_csv_data(rows, 10);

        group.throughput(Throughput::Bytes(csv_data.len() as u64));

        group.bench_with_input(
            BenchmarkId::new("zero_copy", rows),
            &csv_data,
            |b, data| {
                b.iter(|| {
                    let mut row_count = 0;
                    let mut field_count = 0;
                    for row in parse_csv(data, ',') {
                        row_count += 1;
                        field_count += row.fields.len();
                    }
                    black_box((row_count, field_count));
                });
            },
        );

        group.bench_with_input(
            BenchmarkId::new("allocating", rows),
            &csv_data,
            |b, data| {
                b.iter(|| {
                    let rows: Vec<Vec<String>> = data
                        .lines()
                        .map(|line| line.split(',').map(String::from).collect())
                        .collect();
                    black_box(rows.len());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// String Interning Benchmarks
//=============================================================================

fn intern_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("string_intern");

    for count in [100, 1000, 10000] {
        let strings: Vec<String> = (0..count)
            .map(|i| format!("string_{}", i % 100))
            .collect();

        group.bench_with_input(BenchmarkId::new("intern", count), &strings, |b, strings| {
            b.iter(|| {
                let mut interner = StringInterner::new();
                for s in strings {
                    let interned = interner.intern(s);
                    black_box(interned);
                }
            });
        });
    }

    group.finish();
}

//=============================================================================
// Trim Benchmarks
//=============================================================================

fn trim_benchmark(c: &mut Criterion) {
    let strings: Vec<String> = (0..1000)
        .map(|_| "   some text with whitespace   ".to_string())
        .collect();

    c.bench_function("trim_zero_copy", |b| {
        b.iter(|| {
            for s in &strings {
                let trimmed = trim(s);
                black_box(trimmed);
            }
        });
    });
}

//=============================================================================
// Integer Parsing Benchmarks
//=============================================================================

fn parse_int_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("parse_int");

    let numbers: Vec<String> = (0..1000).map(|i| format!("{}", i * 12345)).collect();

    group.bench_function("from_str", |b| {
        b.iter(|| {
            for s in &numbers {
                let result: Option<i32> = parse_int(s);
                black_box(result);
            }
        });
    });

    group.bench_function("str_parse", |b| {
        b.iter(|| {
            for s in &numbers {
                let result: Result<i32, _> = s.parse();
                black_box(result);
            }
        });
    });

    group.finish();
}

//=============================================================================
// String Comparison Benchmarks
//=============================================================================

fn compare_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("string_compare");

    for size in [16, 256, 4096, 65536] {
        let a = generate_random_string(size);
        let mut b = a.clone();
        if !b.is_empty() {
            unsafe {
                b.as_bytes_mut()[size - 1] = b'X';
            }
        }

        group.throughput(Throughput::Bytes(size as u64));

        group.bench_with_input(BenchmarkId::new("fast_compare", size), &(&a, &b), |b, (a, b_str)| {
            b.iter(|| {
                let result = fast_compare(a, b_str);
                black_box(result);
            });
        });

        group.bench_with_input(BenchmarkId::new("std_cmp", size), &(&a, &b), |b, (a, b_str)| {
            b.iter(|| {
                let result = a.cmp(b_str);
                black_box(result);
            });
        });
    }

    group.finish();
}

//=============================================================================
// Zero-Copy Buffer Benchmarks
//=============================================================================

fn buffer_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("buffer_append");

    for chunk_size in [16, 256, 4096] {
        let chunk = generate_random_string(chunk_size);

        group.throughput(Throughput::Bytes((chunk_size * 100) as u64));

        group.bench_with_input(
            BenchmarkId::new("zero_copy_buffer", chunk_size),
            &chunk,
            |b, chunk| {
                b.iter(|| {
                    let mut buffer = ZeroCopyBuffer::with_capacity(chunk_size * 100);
                    for _ in 0..100 {
                        buffer.push_str(chunk);
                    }
                    black_box(buffer.as_str());
                });
            },
        );

        group.bench_with_input(
            BenchmarkId::new("string_push", chunk_size),
            &chunk,
            |b, chunk| {
                b.iter(|| {
                    let mut buffer = String::with_capacity(chunk_size * 100);
                    for _ in 0..100 {
                        buffer.push_str(chunk);
                    }
                    black_box(buffer.as_ptr());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// Find All Benchmarks
//=============================================================================

fn find_all_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("find_all");

    for repeat in [10, 100, 1000, 10000] {
        let haystack: String = (0..repeat)
            .map(|_| "the quick brown fox jumps over the lazy dog\n")
            .collect();

        group.throughput(Throughput::Bytes(haystack.len() as u64));

        group.bench_with_input(
            BenchmarkId::new("find_all", repeat),
            &haystack,
            |b, haystack| {
                b.iter(|| {
                    let positions = find_all(haystack, "the");
                    black_box(positions.len());
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// JSON Path Access Benchmarks
//=============================================================================

fn json_path_benchmark(c: &mut Criterion) {
    let json = r#"{
        "user": {
            "name": "John Doe",
            "age": 30,
            "email": "john@example.com"
        },
        "active": true,
        "score": 95.5
    }"#;

    c.bench_function("json_path_access", |b| {
        b.iter(|| {
            let accessor = JsonPathAccessor::new(json);
            let name = accessor.get_string("user.name");
            let age = accessor.get_number("user.age");
            black_box((name, age));
        });
    });
}

//=============================================================================
// Cache Efficiency Benchmarks
//=============================================================================

fn cache_efficiency_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("cache_efficiency");

    for count in [100, 1000, 10000, 100000] {
        let strings: Vec<String> = (0..count).map(|_| generate_random_string(64)).collect();

        group.bench_with_input(
            BenchmarkId::new("sequential", count),
            &strings,
            |b, strings| {
                b.iter(|| {
                    let total_len: usize = strings.iter().map(|s| s.len()).sum();
                    black_box(total_len);
                });
            },
        );

        let mut indices: Vec<usize> = (0..count).collect();
        use rand::seq::SliceRandom;
        indices.shuffle(&mut rand::thread_rng());

        group.bench_with_input(
            BenchmarkId::new("random", count),
            &(strings.clone(), indices.clone()),
            |b, (strings, indices)| {
                b.iter(|| {
                    let total_len: usize = indices.iter().map(|&i| strings[i].len()).sum();
                    black_box(total_len);
                });
            },
        );
    }

    group.finish();
}

//=============================================================================
// CowString Benchmarks
//=============================================================================

fn cow_string_benchmark(c: &mut Criterion) {
    let mut group = c.benchmark_group("cow_string");

    let source = generate_random_string(1000);

    group.bench_function("create_borrowed", |b| {
        b.iter(|| {
            let cow = CowString::borrowed(&source);
            black_box(cow.as_str());
        });
    });

    group.bench_function("create_owned", |b| {
        b.iter(|| {
            let cow = CowString::owned(source.clone());
            black_box(cow.as_str());
        });
    });

    group.bench_function("modify_borrowed", |b| {
        b.iter(|| {
            let mut cow = CowString::borrowed(&source);
            cow.push_str("!");
            black_box(cow.as_str());
        });
    });

    group.finish();
}

criterion_group!(
    benches,
    string_clone_benchmark,
    cow_benchmark,
    split_benchmark,
    csv_benchmark,
    intern_benchmark,
    trim_benchmark,
    parse_int_benchmark,
    compare_benchmark,
    buffer_benchmark,
    find_all_benchmark,
    json_path_benchmark,
    cache_efficiency_benchmark,
    cow_string_benchmark,
);

criterion_main!(benches);
