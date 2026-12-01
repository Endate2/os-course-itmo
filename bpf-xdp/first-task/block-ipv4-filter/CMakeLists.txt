cmake_minimum_required(VERSION 3.16)
project(block-ipv4-filter C)

set(CMAKE_C_STANDARD 11)
add_executable(block-ipv4-filter load_xdp.c)
target_compile_options(block-ipv4-filter PRIVATE -Wall -Wextra)