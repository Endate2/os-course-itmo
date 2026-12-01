#pragma once
#include <linux/bpf.h>
#define WINDOW_LENGTH 1000000000ULL
#define MAX_COUNT_WINDOW 5

struct rate_state {
    __u64 window_start_ns;
    __u64 passed_in_window;
};

struct ip_stats {
    __u64 passed;
    __u64 dropped;
};

struct map_def {
    __u32 type;
    __u32 key_size;
    __u32 value_size;
    __u32 max_entries;
};