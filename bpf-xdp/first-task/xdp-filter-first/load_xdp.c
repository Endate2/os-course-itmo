#define _GNU_SOURCE
#include <linux/bpf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>

int main(int argc, char *argv[]) {
    if (argc != 2) {
        return EXIT_FAILURE;
    }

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

    if (st.st_size <= 0 || st.st_size % sizeof(struct bpf_insn) != 0 || (uintmax_t)st.st_size > SIZE_MAX || (uintmax_t)st.st_size / sizeof(struct bpf_insn) > UINT32_MAX) {
        close(fd);
        return EXIT_FAILURE;
    }

    size_t size = (size_t)st.st_size;
    struct bpf_insn *insns = malloc(size);
    if (!insns) {
        perror("malloc");
        close(fd);
        return EXIT_FAILURE;
    }

    size_t done = 0;
    while (done < size) {
        ssize_t n = read(fd, (char *)insns + done, size - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;

            perror("read");
            free(insns);
            close(fd);
            return EXIT_FAILURE;
        }

        if (n == 0) {
            free(insns);
            close(fd);
            return EXIT_FAILURE;
        }

        done += (size_t)n;
    }
    close(fd);

    const char license[] = "GPL";
    char log[65536] = {0};

    union bpf_attr attr = {0};
    attr.prog_type = BPF_PROG_TYPE_XDP;
    attr.insn_cnt = (__u32)(size / sizeof(struct bpf_insn));
    attr.insns = (__u64)(uintptr_t)insns;
    attr.license = (__u64)(uintptr_t)license;
    attr.log_buf = (__u64)(uintptr_t)log;
    attr.log_size = sizeof(log);
    attr.log_level = 1;

    int prog_fd = syscall(SYS_bpf, BPF_PROG_LOAD, &attr, sizeof(attr));
    free(insns);

    if (prog_fd < 0) {
        perror("BPF_PROG_LOAD");
        fprintf(stderr, "%s\n", log);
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

    printf("Filter returned: %u (expected XDP_PASS = %u)\n", test.test.retval, (unsigned int)XDP_PASS);

    close(prog_fd);
    return test.test.retval == XDP_PASS ? EXIT_SUCCESS : EXIT_FAILURE;
}