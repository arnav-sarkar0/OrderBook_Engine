cmake_minimum_required(VERSION 3.16)
project(OrderBookEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Needed for std::thread (queue_bench uses a producer/consumer thread pair).
find_package(Threads REQUIRED)

# Default to a Release build (with optimizations) if nothing else was
# requested — you want -O2/-O3 for benchmarking, not an unoptimized debug
# build, or your numbers will be meaningless.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Library: everything except main.cpp, so it can also be reused/tested
# independently of the benchmark executable later if you add unit tests.
add_library(orderbook_core
    src/Order.cpp
    src/PriceLevel.cpp
    src/OrderBook.cpp
    src/FlatOrderBook.cpp
    src/Trade.cpp
)

target_include_directories(orderbook_core PUBLIC include)

# Toggle for A/B benchmarking the pool allocator's impact:
#   cmake -S . -B build-pool   -DCMAKE_BUILD_TYPE=Release -DUSE_POOL_ALLOCATOR=ON
#   cmake -S . -B build-nopool -DCMAKE_BUILD_TYPE=Release -DUSE_POOL_ALLOCATOR=OFF
# PUBLIC (not PRIVATE) is required here: PriceLevel.hpp's OrderList type
# alias changes based on this macro, so every translation unit that touches
# a PriceLevel - including orderbook_bench and orderbook_tests, not just
# orderbook_core's own .cpp files - must be compiled with the same macro
# state. PUBLIC propagates the definition to anything that links against
# this target, avoiding an ODR violation from mismatched PriceLevel layouts.
option(USE_POOL_ALLOCATOR "Use a custom free-list pool allocator for PriceLevel's order list nodes instead of the default std::allocator" ON)
if(USE_POOL_ALLOCATOR)
    target_compile_definitions(orderbook_core PUBLIC USE_POOL_ALLOCATOR)
endif()

target_compile_options(orderbook_core PRIVATE
    -Wall -Wextra
    $<$<CONFIG:Release>:-O3>
)

# Benchmark executable
add_executable(orderbook_bench src/main.cpp)
target_link_libraries(orderbook_bench PRIVATE orderbook_core)
target_compile_options(orderbook_bench PRIVATE
    -Wall -Wextra
    $<$<CONFIG:Release>:-O3>
)

# Queue benchmark - producer thread -> SpscRingBuffer -> consumer/matching
# thread. Separate executable from orderbook_bench since it exercises a
# genuinely different architecture (cross-thread handoff) rather than a
# direct in-process function call.
add_executable(orderbook_queue_bench src/queue_bench.cpp)
target_link_libraries(orderbook_queue_bench PRIVATE orderbook_core Threads::Threads)
target_compile_options(orderbook_queue_bench PRIVATE
    -Wall -Wextra
    $<$<CONFIG:Release>:-O3>
)

# Test executable - a small dependency-free test harness (see
# tests/test_main.cpp), so no external test framework needs to be fetched
# or installed.
enable_testing()
add_executable(orderbook_tests tests/test_main.cpp)
target_link_libraries(orderbook_tests PRIVATE orderbook_core)
target_compile_options(orderbook_tests PRIVATE -Wall -Wextra)
add_test(NAME orderbook_tests COMMAND orderbook_tests)
