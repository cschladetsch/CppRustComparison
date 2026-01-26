add_library(async_io_lib STATIC
    src/async_pipeline.cpp
    src/task_scheduler.cpp
)

target_include_directories(async_io_lib PUBLIC include)
target_compile_features(async_io_lib PUBLIC cxx_std_20)

# Platform-specific settings
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(async_io_lib PUBLIC pthread)
elseif(WIN32)
    target_link_libraries(async_io_lib PUBLIC ws2_32)
endif()

# Benchmark executable
add_executable(bench_async_io
    bench/async_io_benchmark.cpp
)

target_link_libraries(bench_async_io PRIVATE async_io_lib benchmark::benchmark)

# Test executable
add_executable(test_async_io
    test/test_async_io.cpp
)

target_link_libraries(test_async_io PRIVATE async_io_lib)
