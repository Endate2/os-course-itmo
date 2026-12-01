cmake_minimum_required(VERSION 3.16)
project(xdp_filter_first C)

set(CMAKE_C_STANDARD 11)
add_executable(xdp_filter_first load_xdp.c)
target_compile_options(xdp_filter_first PRIVATE -Wall -Wextra)