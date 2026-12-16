# A separate project that uses an installed optima, as an SDK user would.
# scripts/verify.sh builds it against the install tree and compares its output with the CLI's.
cmake_minimum_required(VERSION 3.21)
project(optima_consumer LANGUAGES CXX)
find_package(optima 0.1 REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE optima::optima)
