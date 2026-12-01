#define _GNU_SOURCE

#include <linux/bpf.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <errno.h>
#include <net/if.h>
#include <stdlib.h>
#include <string.h>

#include "rps.bpf.h"

static void print_stats(int fd) {
    __u32 key, next;
    const void *previous = NULL;

    printf("%-15s %12s %12s\n", "IP", "PASSED", "DROPPED");

    while (bpf_map_get_next_key(fd, previous, &next) == 0) {
        struct ip_stats stats;

        if (bpf_map_lookup_elem(fd, &next, &stats) < 0) {
            perror("bpf_map_lookup_elem");
            return;
        }

        struct in_addr addr = { .s_addr = next };
        printf("%-15s %12llu %12llu\n", inet_ntoa(addr), (unsigned long long)stats.passed, (unsigned long long)stats.dropped);

        key = next;
        previous = &key;
    }

    if (errno != ENOENT) {
        perror("BPF_MAP_GET_NEXT_KEY");
    }

    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc != 3) {
        return EXIT_FAILURE;
    }

    unsigned int ifindex = if_nametoindex(argv[2]);
    if (!ifindex) {
        perror("if_nametoindex");
        return EXIT_FAILURE;
    }

    struct bpf_object *obj = bpf_object__open_file(argv[1], NULL);
    int err;

    if (!obj) {
        return EXIT_FAILURE;
    }

    err = bpf_object__load(obj);
    if (err) {
        bpf_object__close(obj);
        return EXIT_FAILURE;
    }

    struct bpf_program *prog = bpf_object__find_program_by_name(obj, "bad");
    if (!prog) {
        bpf_object__close(obj);
        return EXIT_FAILURE;
    }

    int stats_fd = bpf_object__find_map_fd_by_name(obj, "ip_stats");
    if (stats_fd < 0) {
        bpf_object__close(obj);
        return EXIT_FAILURE;
    }

    struct bpf_link *link = bpf_program__attach_xdp(prog, ifindex);
    if (!link) {
        bpf_object__close(obj);
        return EXIT_FAILURE;
    }

    getchar();
    print_stats(stats_fd);

    bpf_link__destroy(link);
    bpf_object__close(obj);

    return EXIT_SUCCESS;
}