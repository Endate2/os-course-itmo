cmake_minimum_required(VERSION 3.16)
project(bpf_xdp_libbpf_second C)

set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBBPF REQUIRED IMPORTED_TARGET libbpf)

add_executable(bpf_xdp_libbpf_second load_rps_libbpf.bpf.c)
target_link_libraries(bpf_xdp_libbpf_second PRIVATE PkgConfig::LIBBPF)
target_compile_options(bpf_xdp_libbpf_second PRIVATE -Wall -Wextra)
