cmake_minimum_required(VERSION 3.16)
project(block-ip-filter C)

set(CMAKE_C_STANDARD 11)
add_executable(block-ip-filter load_xdp.c)
target_compile_options(block-ip-filter PRIVATE -Wall -Wextra)