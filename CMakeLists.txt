cmake_minimum_required(VERSION 3.10)
project(orderbook CXX)
find_package(Threads REQUIRED)


set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories("${CMAKE_CURRENT_SOURCE_DIR}/include")

add_executable(obook_smoke      src/smoke.cpp)
add_executable(obook_dummy src/obook_dummy.cpp)
add_executable(queue_smoke      src/queue_smoke.cpp)
add_executable(spsc_smoke       src/spsc_smoke.cpp)
add_executable(order_book_smoke src/order_book_smoke.cpp)
add_executable(replay_demo src/replay_demo.cpp)
add_executable(invariants_smoke src/invariants_smoke.cpp)
add_executable(stress_bench     src/stress_bench.cpp)

add_executable(qp_demo src/qp_demo.cpp)


add_executable(spsc_bench src/spsc_bench.cpp)
target_link_libraries(spsc_bench PRIVATE Threads::Threads)

add_executable(bench src/bench.cpp)
target_link_libraries(bench PRIVATE Threads::Threads)

add_executable(bench_mixed src/bench_mixed.cpp)
target_link_libraries(bench PRIVATE Threads::Threads)



foreach(tgt IN ITEMS obook_smoke queue_smoke spsc_smoke order_book_smoke)
  if (MSVC)
    target_compile_options(${tgt} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
  endif()
endforeach()
