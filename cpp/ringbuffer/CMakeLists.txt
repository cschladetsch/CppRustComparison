add_library(ringbuffer_lib INTERFACE)
target_include_directories(ringbuffer_lib INTERFACE include)
target_compile_features(ringbuffer_lib INTERFACE cxx_std_20)

# Benchmark executable
add_executable(bench_ringbuffer
    bench/ringbuffer_benchmark.cpp
)

target_link_libraries(bench_ringbuffer PRIVATE ringbuffer_lib benchmark::benchmark)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(bench_ringbuffer PRIVATE pthread)
endif()

# Test executable
add_executable(test_ringbuffer
    test/test_ringbuffer.cpp
)

target_link_libraries(test_ringbuffer PRIVATE ringbuffer_lib)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(test_ringbuffer PRIVATE pthread)
endif()
