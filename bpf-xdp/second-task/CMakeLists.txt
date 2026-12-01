cmake_minimum_required(VERSION 3.16)
project(bpf_xdp_second C)

set(CMAKE_C_STANDARD 11)

add_executable(bpf_xdp_second load_rps.bpf.c)
target_compile_options(bpf_xdp_second PRIVATE -Wall -Wextra)