cmake_minimum_required(VERSION 3.20)
project(CppRustComparison VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Release by default
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG")
    set(CMAKE_CXX_FLAGS_DEBUG "-O0 -g -fsanitize=address,undefined")
elseif(MSVC)
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /DNDEBUG")
    set(CMAKE_CXX_FLAGS_DEBUG "/Od /Zi")
endif()

# Find Google Benchmark
find_package(benchmark QUIET)
if(NOT benchmark_FOUND)
    include(FetchContent)
    FetchContent_Declare(
        benchmark
        GIT_REPOSITORY https://github.com/google/benchmark.git
        GIT_TAG v1.8.3
    )
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(benchmark)
endif()

# Find or fetch nlohmann_json for JSON output
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
    include(FetchContent)
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

# Add subdirectories
add_subdirectory(raii)
add_subdirectory(ringbuffer)
add_subdirectory(async_io)
add_subdirectory(string_processing)

# Custom target to run all benchmarks
add_custom_target(run_all_benchmarks
    COMMAND $<TARGET_FILE:bench_raii> --benchmark_format=json --benchmark_out=${CMAKE_BINARY_DIR}/results/raii.json
    COMMAND $<TARGET_FILE:bench_ringbuffer> --benchmark_format=json --benchmark_out=${CMAKE_BINARY_DIR}/results/ringbuffer.json
    COMMAND $<TARGET_FILE:bench_async_io> --benchmark_format=json --benchmark_out=${CMAKE_BINARY_DIR}/results/async_io.json
    COMMAND $<TARGET_FILE:bench_string_processing> --benchmark_format=json --benchmark_out=${CMAKE_BINARY_DIR}/results/string_processing.json
    DEPENDS bench_raii bench_ringbuffer bench_async_io bench_string_processing
    COMMENT "Running all C++ benchmarks"
)
