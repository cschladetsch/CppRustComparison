add_library(raii_lib STATIC
    src/resource_manager.cpp
    src/memory_pool.cpp
    src/file_handle.cpp
)

target_include_directories(raii_lib PUBLIC include)
target_compile_features(raii_lib PUBLIC cxx_std_20)

# Benchmark executable
add_executable(bench_raii
    bench/raii_benchmark.cpp
)

target_link_libraries(bench_raii PRIVATE raii_lib benchmark::benchmark nlohmann_json::nlohmann_json)

# Test executable (optional)
add_executable(test_raii
    test/test_raii.cpp
)

target_link_libraries(test_raii PRIVATE raii_lib)
