#define _GNU_SOURCE
#include <linux/bpf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <net/if.h>

int main(int argc, char *argv[]) {
    if (argc != 3) {
        return EXIT_FAILURE;
    }

    size_t size;

    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) {
        perror("open");
        return EXIT_FAILURE;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        perror("fstat");
        close(fd);
        return EXIT_FAILURE;
    }

    size = st.st_size;
    if (size % sizeof(struct bpf_insn) != 0) {
        close(fd);
        return EXIT_FAILURE;
    }

    struct bpf_insn *insns = malloc(size);
    if (insns == NULL) {
        perror("malloc");
        close(fd);
        return EXIT_FAILURE;
    }

    unsigned int ifindex = if_nametoindex(argv[2]);
    if (ifindex == 0) {
        perror("if_nametoindex");
        free(insns);
        close(fd);
        return EXIT_FAILURE;
    }

    size_t done = 0;

    while (done < size) {
        ssize_t n = read(fd, (char *) insns + done, size - done);

        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("read");
            close(fd);
            free(insns);
            return EXIT_FAILURE;
        }

        if (n == 0) {
            perror("read");
            close(fd);
            free(insns);
            return EXIT_FAILURE;
        }

        done += (size_t)n;
    }
    close(fd);

    size_t count = size / sizeof(struct bpf_insn);

    const char license[] = "GPL";
    char log[65536] = {0};

    union bpf_attr attr;
    memset(&attr, 0, sizeof(attr));

    attr.prog_type = BPF_PROG_TYPE_XDP;
    attr.insn_cnt = (__u32)count;
    attr.insns = (__u64)(uintptr_t)insns;
    attr.license = (__u64)(uintptr_t)license;
    attr.log_buf = (__u64)(uintptr_t)log;
    attr.log_size = sizeof(log);
    attr.log_level = 1;

    int prog_fd = syscall(SYS_bpf, BPF_PROG_LOAD, &attr, sizeof(attr));
    if (prog_fd < 0) {
        perror("BPF_PROG_LOAD");
        fprintf(stderr, "%s\n", log);
        free(insns);
        return EXIT_FAILURE;
    }

    free(insns);

    union bpf_attr link_attr;
    memset(&link_attr, 0, sizeof(link_attr));

    link_attr.link_create.prog_fd = prog_fd;
    link_attr.link_create.target_ifindex = ifindex;
    link_attr.link_create.attach_type = BPF_XDP;

    int link_fd = syscall(SYS_bpf, BPF_LINK_CREATE, &link_attr, sizeof(link_attr));

    if (link_fd < 0) {
        perror("BPF_LINK_CREATE");
        close(prog_fd);
        return EXIT_FAILURE;
    }
    unsigned char packet[64] = {0};

    union bpf_attr test = {0};
    test.test.prog_fd = prog_fd;
    test.test.data_in = (__u64)(uintptr_t)packet;
    test.test.data_size_in = sizeof(packet);
    test.test.repeat = 1;

    int result = syscall(SYS_bpf, BPF_PROG_TEST_RUN, &test, sizeof(test));
    if (result < 0) {
        perror("BPF_PROG_TEST_RUN");
        close(prog_fd);
        return EXIT_FAILURE;
    }
    getchar();
}