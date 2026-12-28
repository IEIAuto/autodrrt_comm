cmake_minimum_required(VERSION 3.16)
project(autodrrt_comm_benchmarks LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(autodrrt_comm 0.5 CONFIG REQUIRED)

add_executable(bench_latency_sweep bench_latency_sweep.cpp)
target_link_libraries(bench_latency_sweep PRIVATE autodrrt_comm::autodrrt_comm)
