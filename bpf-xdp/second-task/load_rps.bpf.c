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
#include "rps.bpf.h"
#include <elf.h>
#include <arpa/inet.h>

static void print_stats(int stats_fd) {
    __u32 key = 0;
    __u32 next_key = 0;

    union bpf_attr attr = {
        .map_fd = stats_fd,
        .key = 0,
        .next_key = (__u64)(uintptr_t)&next_key,
    };

    printf("%-15s %12s %12s\n", "IP", "PASSED", "DROPPED");

    while (syscall(SYS_bpf, BPF_MAP_GET_NEXT_KEY, &attr, sizeof(attr)) == 0) {
        struct ip_stats stats = {0};

        union bpf_attr lookup = {
            .map_fd = stats_fd,
            .key = (__u64)(uintptr_t)&next_key,
            .value = (__u64)(uintptr_t)&stats,
        };

        if (syscall(SYS_bpf, BPF_MAP_LOOKUP_ELEM, &lookup, sizeof(lookup)) < 0) {
            perror("BPF_MAP_LOOKUP_ELEM");
            return;
        }

        struct in_addr addr = { .s_addr = next_key };
        printf("%-15s %12llu %12llu\n", inet_ntoa(addr), (unsigned long long)stats.passed, (unsigned long long)stats.dropped);

        key = next_key;
        attr.key = (__u64)(uintptr_t)&key;

    }

    if (errno != ENOENT) {
        perror("BPF_MAP_GET_NEXT_KEY");
    }

    fflush(stdout);
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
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

    size_t size = st.st_size;
    char *buf = malloc(size);
    if (buf == NULL) {
        perror("malloc");
        close(fd);
        return EXIT_FAILURE;
    }

    size_t done = 0;

    while (done < size) {
        ssize_t n = read(fd, buf + done, size - done);

        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("read");
            close(fd);
            free(buf);
            return EXIT_FAILURE;
        }

        if (n == 0) {
            fprintf(stderr, "Неожиданный конец файла\n");
            close(fd);
            free(buf);
            return EXIT_FAILURE;
        }

        done += (size_t)n;
    }
    close(fd);

    if (size < sizeof(Elf64_Ehdr)) {
        fprintf(stderr,"очень маленький размер для ELF");
        free(buf);
        return EXIT_FAILURE;
    }

    Elf64_Ehdr ehdr;
    memcpy(&ehdr, buf, sizeof(ehdr));

    if (memcmp(ehdr.e_ident, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "Файл не является ELF\n");
        free(buf);
        return EXIT_FAILURE;
    }

    Elf64_Shdr names_section;

    memcpy(&names_section, buf + ehdr.e_shoff + ehdr.e_shstrndx * sizeof(Elf64_Shdr), sizeof(names_section));

    Elf64_Shdr maps_section = {0};
    Elf64_Shdr xdp_section = {0};
    Elf64_Shdr sym_table = {0};
    Elf64_Shdr relocation_table = {0};

    size_t xdp_index = 0;

    for (size_t i = 0; i < ehdr.e_shnum; i++) {
        Elf64_Shdr section;

        memcpy(&section, buf + ehdr.e_shoff + i * sizeof(Elf64_Shdr), sizeof(section));

        const char *name = buf + names_section.sh_offset + section.sh_name;

        if (strcmp(name, "maps") == 0) {
            maps_section = section;
        } else if (strcmp(name, "xdp") == 0) {
            xdp_section = section;
            xdp_index = i;
        }else if (section.sh_type == SHT_SYMTAB) {
            sym_table = section;
        }
    }

    for (size_t i = 0; i < ehdr.e_shnum; i++) {
        Elf64_Shdr section;

        memcpy(&section, buf + ehdr.e_shoff + i * sizeof(Elf64_Shdr), sizeof(section));

        if (section.sh_type == SHT_REL && section.sh_info == xdp_index) {
            relocation_table = section;
        }
    }

    if (maps_section.sh_size == 0 || maps_section.sh_size % sizeof(struct map_def) != 0) {
        fprintf(stderr, "некорректный размер секции maps\n");
        free(buf);
        return EXIT_FAILURE;
    }

    size_t map_count = maps_section.sh_size / sizeof(struct map_def);

    int *maps_fd = calloc(map_count, sizeof(*maps_fd));
    if (maps_fd == NULL) {
        perror("calloc");
        free(buf);
        return EXIT_FAILURE;
    }

    for (size_t i = 0; i < map_count; i++) {
        struct map_def def;

        memcpy(&def, buf + maps_section.sh_offset + i * sizeof(struct map_def), sizeof(struct map_def));

        union bpf_attr attr = {
            .map_type = def.type,
            .key_size = def.key_size,
            .value_size = def.value_size,
            .max_entries = def.max_entries,
        };

        int fd = syscall(SYS_bpf, BPF_MAP_CREATE, &attr, sizeof(attr));

        if (fd < 0) {
            perror("syscall ошибка map_create");
            for (size_t j = 0; j < i; j++) {
                close(maps_fd[j]);
            }
            free(maps_fd);
            free(buf);
            return EXIT_FAILURE;
        }

        maps_fd[i] = fd;
    }

    Elf64_Shdr strings;
    memcpy(&strings, buf + ehdr.e_shoff + sym_table.sh_link * sizeof(strings), sizeof(strings));

    int stats_map_fd = 0;
    size_t symbol_count = sym_table.sh_size / sizeof(Elf64_Sym);

    for (size_t i = 0; i < symbol_count; i++) {
        Elf64_Sym record_in_symbil_table;
        memcpy(&record_in_symbil_table, buf + sym_table.sh_offset + i * sizeof(Elf64_Sym), sizeof(record_in_symbil_table));

        const char *name = buf + strings.sh_offset + record_in_symbil_table.st_name;

        if (strcmp(name, "ip_stats") == 0) {
            size_t index = record_in_symbil_table.st_value / sizeof(struct map_def);
            stats_map_fd = maps_fd[index];
            break;
        }
    }

    struct bpf_insn *insns = (struct bpf_insn *)(buf + xdp_section.sh_offset);
    size_t insn_count = xdp_section.sh_size / sizeof(struct bpf_insn);
    size_t relocation_count = relocation_table.sh_size / sizeof(Elf64_Rel);

    for (size_t i = 0; i < relocation_count; i++) {

        Elf64_Rel rel;
        memcpy(&rel, buf + relocation_table.sh_offset + i * sizeof(Elf64_Rel), sizeof(rel));

        if (ELF64_R_TYPE(rel.r_info) != R_BPF_64_64) {
            fprintf(stderr, "неподдерживаемый тип релокации\n");
            for (size_t j = 0; j < map_count; j++) {
                close(maps_fd[j]);
            }
            free(maps_fd);
            free(buf);
            return EXIT_FAILURE;
        }

        size_t symbol_index = ELF64_R_SYM(rel.r_info);
        Elf64_Sym symbol;
        memcpy(&symbol, buf + sym_table.sh_offset + symbol_index * sizeof(Elf64_Sym), sizeof(symbol));

        size_t map_index = symbol.st_value / sizeof(struct map_def);

        if (map_index >= map_count) {
            fprintf(stderr, "некорректный индекс map\n");
            for (size_t j = 0; j < map_count; j++) {
                close(maps_fd[j]);
            }
            free(maps_fd);
            free(buf);
            return EXIT_FAILURE;
        }

        size_t instr_index = rel.r_offset / sizeof(struct bpf_insn);

        insns[instr_index].src_reg = BPF_PSEUDO_MAP_FD;
        insns[instr_index].imm = maps_fd[map_index];
        insns[instr_index + 1].imm = 0;
    }

    union bpf_attr attr;
    memset(&attr, 0, sizeof(attr));

    const char license[] = "GPL";
    char log[65536] = {0};

    attr.prog_type = BPF_PROG_TYPE_XDP;
    attr.insn_cnt = (__u32)insn_count;
    attr.insns = (__u64)(uintptr_t)insns;
    attr.license = (__u64)(uintptr_t)license;
    attr.log_buf = (__u64)(uintptr_t)log;
    attr.log_size = sizeof(log);
    attr.log_level = 1;


    int prog_fd = syscall(SYS_bpf, BPF_PROG_LOAD, &attr, sizeof(attr));
    if (prog_fd < 0) {
        perror("BPF_PROG_LOAD");
        fprintf(stderr, "%s\n", log);
        for (size_t j = 0; j < map_count; j++) {
            close(maps_fd[j]);
        }
        free(buf);
        free(maps_fd);
        return EXIT_FAILURE;
    }

    unsigned int ifindex = if_nametoindex(argv[2]);
    if (ifindex == 0) {
        perror("if_nametoindex");
        for (size_t j = 0; j < map_count; j++) {
            close(maps_fd[j]);
        }
        free(buf);
        free(maps_fd);
        close(prog_fd);
        return EXIT_FAILURE;
    }

    union bpf_attr link_attr;
    memset(&link_attr, 0, sizeof(link_attr));

    link_attr.link_create.prog_fd = prog_fd;
    link_attr.link_create.target_ifindex = ifindex;
    link_attr.link_create.attach_type = BPF_XDP;

    int link_fd = syscall(SYS_bpf, BPF_LINK_CREATE, &link_attr, sizeof(link_attr));

    if (link_fd < 0) {
        perror("BPF_LINK_CREATE");
        for (size_t j = 0; j < map_count; j++) {
            close(maps_fd[j]);
        }
        free(buf);
        close(prog_fd);
        free(maps_fd);
        return EXIT_FAILURE;
    }

    getchar();

    if (stats_map_fd > 0) {
        print_stats(stats_map_fd);
    }else {
        perror("stats_map_fd неверный");
    }

    close(link_fd);
    close(prog_fd);
    for (size_t j = 0; j < map_count; j++) {
        close(maps_fd[j]);
    }
    free(buf);
    free(maps_fd);

    return EXIT_SUCCESS;
}