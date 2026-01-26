#include <benchmark/benchmark.h>
#include "string_processing.hpp"

#include <string>
#include <vector>
#include <random>
#include <sstream>

using namespace strproc;

// Generate test data
static std::string generate_csv_data(size_t rows, size_t cols) {
    std::ostringstream oss;
    for (size_t r = 0; r < rows; ++r) {
        for (size_t c = 0; c < cols; ++c) {
            if (c > 0) oss << ',';
            oss << "field_" << r << "_" << c;
        }
        oss << '\n';
    }
    return oss.str();
}

static std::string generate_random_string(size_t len) {
    static const char charset[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    static std::mt19937 gen(42);
    static std::uniform_int_distribution<> dist(0, sizeof(charset) - 2);

    std::string result;
    result.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        result += charset[dist(gen)];
    }
    return result;
}

//=============================================================================
// String View vs String Benchmarks
//=============================================================================

static void BM_StringCopy(benchmark::State& state) {
    std::string source = generate_random_string(state.range(0));

    for (auto _ : state) {
        std::string copy = source;
        benchmark::DoNotOptimize(copy.data());
    }

    state.SetBytesProcessed(state.iterations() * source.size());
}

static void BM_StringViewCreation(benchmark::State& state) {
    std::string source = generate_random_string(state.range(0));

    for (auto _ : state) {
        std::string_view view = source;
        benchmark::DoNotOptimize(view.data());
    }

    state.SetBytesProcessed(state.iterations() * source.size());
}

BENCHMARK(BM_StringCopy)->Range(16, 1 << 20);
BENCHMARK(BM_StringViewCreation)->Range(16, 1 << 20);

//=============================================================================
// SSO Benchmarks
//=============================================================================

static void BM_SSO_SmallString(benchmark::State& state) {
    for (auto _ : state) {
        std::string s = "small";
        benchmark::DoNotOptimize(s.data());
    }
}

static void BM_SSO_LargeString(benchmark::State& state) {
    for (auto _ : state) {
        std::string s = "this string is longer than SSO capacity allows";
        benchmark::DoNotOptimize(s.data());
    }
}

static void BM_SSO_Check(benchmark::State& state) {
    std::string small = "short";
    std::string large = "this string is definitely too long for SSO";

    for (auto _ : state) {
        SSOString s1(small);
        SSOString s2(large);
        benchmark::DoNotOptimize(s1.is_sso());
        benchmark::DoNotOptimize(s2.is_sso());
    }
}

BENCHMARK(BM_SSO_SmallString);
BENCHMARK(BM_SSO_LargeString);
BENCHMARK(BM_SSO_Check);

//=============================================================================
// Split Benchmarks
//=============================================================================

static void BM_Split_ZeroCopy(benchmark::State& state) {
    std::string data;
    for (int i = 0; i < state.range(0); ++i) {
        if (i > 0) data += ',';
        data += "part" + std::to_string(i);
    }

    for (auto _ : state) {
        size_t count = 0;
        for (auto part : split(data, ',')) {
            benchmark::DoNotOptimize(part.data());
            ++count;
        }
        benchmark::DoNotOptimize(count);
    }

    state.SetItemsProcessed(state.iterations() * state.range(0));
}

static void BM_Split_Allocating(benchmark::State& state) {
    std::string data;
    for (int i = 0; i < state.range(0); ++i) {
        if (i > 0) data += ',';
        data += "part" + std::to_string(i);
    }

    for (auto _ : state) {
        std::vector<std::string> parts;
        std::istringstream iss(data);
        std::string part;
        while (std::getline(iss, part, ',')) {
            parts.push_back(part);
        }
        benchmark::DoNotOptimize(parts.data());
    }

    state.SetItemsProcessed(state.iterations() * state.range(0));
}

BENCHMARK(BM_Split_ZeroCopy)->Range(4, 1024);
BENCHMARK(BM_Split_Allocating)->Range(4, 1024);

//=============================================================================
// CSV Parsing Benchmarks
//=============================================================================

static void BM_CSV_Parse_ZeroCopy(benchmark::State& state) {
    std::string csv_data = generate_csv_data(state.range(0), 10);

    for (auto _ : state) {
        CSVParser parser(csv_data);
        size_t row_count = 0;
        size_t field_count = 0;
        for (const auto& row : parser) {
            ++row_count;
            field_count += row.fields.size();
        }
        benchmark::DoNotOptimize(row_count);
        benchmark::DoNotOptimize(field_count);
    }

    state.SetItemsProcessed(state.iterations() * state.range(0));
    state.SetBytesProcessed(state.iterations() * csv_data.size());
}

static void BM_CSV_Parse_Allocating(benchmark::State& state) {
    std::string csv_data = generate_csv_data(state.range(0), 10);

    for (auto _ : state) {
        std::vector<std::vector<std::string>> rows;
        std::istringstream iss(csv_data);
        std::string line;

        while (std::getline(iss, line)) {
            std::vector<std::string> fields;
            std::istringstream line_stream(line);
            std::string field;

            while (std::getline(line_stream, field, ',')) {
                fields.push_back(field);
            }

            rows.push_back(std::move(fields));
        }

        benchmark::DoNotOptimize(rows.data());
    }

    state.SetItemsProcessed(state.iterations() * state.range(0));
    state.SetBytesProcessed(state.iterations() * csv_data.size());
}

BENCHMARK(BM_CSV_Parse_ZeroCopy)->Range(10, 10000);
BENCHMARK(BM_CSV_Parse_Allocating)->Range(10, 10000);

//=============================================================================
// String Interning Benchmarks
//=============================================================================

static void BM_StringIntern(benchmark::State& state) {
    std::vector<std::string> strings;
    for (int i = 0; i < state.range(0); ++i) {
        strings.push_back("string_" + std::to_string(i % 100));
    }

    for (auto _ : state) {
        StringInterner interner;
        for (const auto& s : strings) {
            auto view = interner.intern(s);
            benchmark::DoNotOptimize(view.data());
        }
    }

    state.SetItemsProcessed(state.iterations() * strings.size());
}

BENCHMARK(BM_StringIntern)->Range(100, 10000);

//=============================================================================
// Trim Benchmarks
//=============================================================================

static void BM_Trim_ZeroCopy(benchmark::State& state) {
    std::vector<std::string> strings;
    for (int i = 0; i < 1000; ++i) {
        strings.push_back("   some text with whitespace   ");
    }

    for (auto _ : state) {
        for (const auto& s : strings) {
            auto trimmed = trim(s);
            benchmark::DoNotOptimize(trimmed.data());
        }
    }

    state.SetItemsProcessed(state.iterations() * strings.size());
}

BENCHMARK(BM_Trim_ZeroCopy);

//=============================================================================
// Integer Parsing Benchmarks
//=============================================================================

static void BM_ParseInt_FromChars(benchmark::State& state) {
    std::vector<std::string> numbers;
    for (int i = 0; i < 1000; ++i) {
        numbers.push_back(std::to_string(i * 12345));
    }

    for (auto _ : state) {
        for (const auto& s : numbers) {
            auto result = parse_int<int>(s);
            benchmark::DoNotOptimize(result);
        }
    }

    state.SetItemsProcessed(state.iterations() * numbers.size());
}

static void BM_ParseInt_Stoi(benchmark::State& state) {
    std::vector<std::string> numbers;
    for (int i = 0; i < 1000; ++i) {
        numbers.push_back(std::to_string(i * 12345));
    }

    for (auto _ : state) {
        for (const auto& s : numbers) {
            int result = std::stoi(s);
            benchmark::DoNotOptimize(result);
        }
    }

    state.SetItemsProcessed(state.iterations() * numbers.size());
}

BENCHMARK(BM_ParseInt_FromChars);
BENCHMARK(BM_ParseInt_Stoi);

//=============================================================================
// String Comparison Benchmarks
//=============================================================================

static void BM_Compare_FastCompare(benchmark::State& state) {
    std::string a = generate_random_string(state.range(0));
    std::string b = a;
    // Make them slightly different at the end
    if (!b.empty()) b.back() = 'X';

    for (auto _ : state) {
        int result = fast_compare(a, b);
        benchmark::DoNotOptimize(result);
    }

    state.SetBytesProcessed(state.iterations() * a.size());
}

static void BM_Compare_StdCompare(benchmark::State& state) {
    std::string a = generate_random_string(state.range(0));
    std::string b = a;
    if (!b.empty()) b.back() = 'X';

    for (auto _ : state) {
        int result = a.compare(b);
        benchmark::DoNotOptimize(result);
    }

    state.SetBytesProcessed(state.iterations() * a.size());
}

BENCHMARK(BM_Compare_FastCompare)->Range(16, 1 << 16);
BENCHMARK(BM_Compare_StdCompare)->Range(16, 1 << 16);

//=============================================================================
// Zero-Copy Buffer Benchmarks
//=============================================================================

static void BM_ZeroCopyBuffer_Append(benchmark::State& state) {
    std::string chunk = generate_random_string(state.range(0));

    for (auto _ : state) {
        ZeroCopyBuffer buffer;
        for (int i = 0; i < 100; ++i) {
            buffer.append(chunk);
        }
        benchmark::DoNotOptimize(buffer.view().data());
    }

    state.SetBytesProcessed(state.iterations() * chunk.size() * 100);
}

static void BM_StdString_Append(benchmark::State& state) {
    std::string chunk = generate_random_string(state.range(0));

    for (auto _ : state) {
        std::string buffer;
        for (int i = 0; i < 100; ++i) {
            buffer.append(chunk);
        }
        benchmark::DoNotOptimize(buffer.data());
    }

    state.SetBytesProcessed(state.iterations() * chunk.size() * 100);
}

BENCHMARK(BM_ZeroCopyBuffer_Append)->Range(16, 4096);
BENCHMARK(BM_StdString_Append)->Range(16, 4096);

//=============================================================================
// Find All Benchmarks
//=============================================================================

static void BM_FindAll(benchmark::State& state) {
    std::string haystack;
    for (int i = 0; i < state.range(0); ++i) {
        haystack += "the quick brown fox jumps over the lazy dog\n";
    }

    for (auto _ : state) {
        auto positions = find_all(haystack, "the");
        benchmark::DoNotOptimize(positions.data());
    }

    state.SetBytesProcessed(state.iterations() * haystack.size());
}

BENCHMARK(BM_FindAll)->Range(10, 10000);

//=============================================================================
// JSON Path Access Benchmarks
//=============================================================================

static void BM_JSONPath_Access(benchmark::State& state) {
    std::string json = R"({
        "user": {
            "name": "John Doe",
            "age": 30,
            "email": "john@example.com"
        },
        "active": true,
        "score": 95.5
    })";

    for (auto _ : state) {
        JSONPathAccessor accessor(json);
        auto name = accessor.get_string("user.name");
        auto age = accessor.get_number("user.age");
        benchmark::DoNotOptimize(name);
        benchmark::DoNotOptimize(age);
    }
}

BENCHMARK(BM_JSONPath_Access);

//=============================================================================
// Cache Efficiency Test
//=============================================================================

static void BM_Sequential_Access(benchmark::State& state) {
    std::vector<std::string> strings;
    for (int i = 0; i < state.range(0); ++i) {
        strings.push_back(generate_random_string(64));
    }

    for (auto _ : state) {
        size_t total_len = 0;
        for (const auto& s : strings) {
            total_len += s.size();
        }
        benchmark::DoNotOptimize(total_len);
    }

    state.SetItemsProcessed(state.iterations() * strings.size());
}

static void BM_Random_Access(benchmark::State& state) {
    std::vector<std::string> strings;
    std::vector<size_t> indices;
    std::mt19937 gen(42);

    for (int i = 0; i < state.range(0); ++i) {
        strings.push_back(generate_random_string(64));
        indices.push_back(i);
    }

    std::shuffle(indices.begin(), indices.end(), gen);

    for (auto _ : state) {
        size_t total_len = 0;
        for (size_t idx : indices) {
            total_len += strings[idx].size();
        }
        benchmark::DoNotOptimize(total_len);
    }

    state.SetItemsProcessed(state.iterations() * strings.size());
}

BENCHMARK(BM_Sequential_Access)->Range(100, 100000);
BENCHMARK(BM_Random_Access)->Range(100, 100000);

BENCHMARK_MAIN();
