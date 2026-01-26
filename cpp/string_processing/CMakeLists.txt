add_library(string_processing_lib INTERFACE)
target_include_directories(string_processing_lib INTERFACE include)
target_compile_features(string_processing_lib INTERFACE cxx_std_20)

# Benchmark executable
add_executable(bench_string_processing
    bench/string_benchmark.cpp
)

target_link_libraries(bench_string_processing PRIVATE string_processing_lib benchmark::benchmark)

# Test executable
add_executable(test_string_processing
    test/test_string.cpp
)

target_link_libraries(test_string_processing PRIVATE string_processing_lib)
