cmake_minimum_required(VERSION 3.16)
project(connect-xdp-filter C)

set(CMAKE_C_STANDARD 11)
add_executable(connect-xdp-filter load_xdp.c)
target_compile_options(connect-xdp-filter PRIVATE -Wall -Wextra)