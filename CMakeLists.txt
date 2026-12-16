cmake_minimum_required(VERSION 3.16)
project(lsm_kv_engine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /O2)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -O3)
endif()

find_package(Threads REQUIRED)

include_directories(include)

add_library(lsm_core STATIC
    src/crc32.cpp
    src/bloom_filter.cpp
    src/wal.cpp
    src/memtable.cpp
    src/sstable.cpp
    src/compaction.cpp
    src/db_engine.cpp
)
target_link_libraries(lsm_core PUBLIC Threads::Threads)

add_executable(lsm_cli src/main.cpp)
target_link_libraries(lsm_cli PRIVATE lsm_core)

add_executable(lsm_tests tests/test_engine.cpp)
target_link_libraries(lsm_tests PRIVATE lsm_core)

add_executable(lsm_bench benchmarks/benchmark.cpp)
target_link_libraries(lsm_bench PRIVATE lsm_core)

enable_testing()
add_test(NAME EngineUnitTests COMMAND lsm_tests)
