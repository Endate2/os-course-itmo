#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include "rps.bpf.h"

struct map_def rates
    __attribute__((section("maps"), used)) = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(__u32),
    .value_size = sizeof(struct rate_state),
    .max_entries = 8192,
};

struct map_def ip_stats
    __attribute__((section("maps"), used)) = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(__u32),
    .value_size = sizeof(struct ip_stats),
    .max_entries = 8192,
};

static void *(*map_lookup)(void *map, const void *key) = (void *)BPF_FUNC_map_lookup_elem;
static long (*map_update)(void *map, const void *key, const void *value, __u64 flags) = (void *)BPF_FUNC_map_update_elem;
static __u64 (*ktime_get_ns)(void) = (void *)BPF_FUNC_ktime_get_ns;

__attribute__((section("xdp"), used))
enum xdp_action bad(struct xdp_md *ctx) {
    void *data = (void *)(long)ctx->data;
    void *data_end = (void *)(long)ctx->data_end;
    struct ethhdr *eth = data;

    if ((void *)(eth + 1) > data_end) {
        return XDP_PASS;
    }

    if (eth->h_proto != __builtin_bswap16(0x0800)) {
        return XDP_PASS;
    }

    struct iphdr *ip = (void *)(eth + 1);

    if ((void *)(ip + 1) > data_end) {
        return XDP_PASS;
    }

    __u32 ip_addr = ip->saddr;

    struct rate_state *state = map_lookup(&rates, &ip_addr);
    struct ip_stats *ip_stat = map_lookup(&ip_stats, &ip_addr);
    __u64 now = ktime_get_ns();

    if (!state) {
        struct rate_state initial_state = {
            .passed_in_window = 0,
            .window_start_ns = now,
        };

        map_update(&rates, &ip_addr, &initial_state, BPF_NOEXIST);

        state = map_lookup(&rates, &ip_addr);

        if (!state) {
            return XDP_PASS;
        }
    }

    if (ip_stat == 0) {
        struct ip_stats initial_ip_stats = {
            .dropped = 0,
            .passed = 0,
        };

        map_update(&ip_stats, &ip_addr, &initial_ip_stats, BPF_NOEXIST);

        ip_stat = map_lookup(&ip_stats, &ip_addr);
    }

    if (now - state->window_start_ns >= WINDOW_LENGTH) {
        state->passed_in_window = 0;
        state->window_start_ns = now;
    }
    if (state->passed_in_window >= MAX_COUNT_WINDOW) {
        if (ip_stat) {
            ip_stat->dropped++;
        }
        return XDP_DROP;
    }

    if (ip_stat) {
        ip_stat->passed++;
    }
    
    state->passed_in_window++;

    return XDP_PASS;
}