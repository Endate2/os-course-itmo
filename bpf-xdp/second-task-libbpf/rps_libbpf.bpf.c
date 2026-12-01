#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include "rps.bpf.h"
#include <bpf/bpf_helpers.h>

struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 8192);
    __type(key, __u32);
    __type(value, struct rate_state);
} rates SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 8192);
    __type(key, __u32);
    __type(value, struct ip_stats);
} ip_stats SEC(".maps");

SEC("xdp")
enum xdp_action bad(struct xdp_md *ctx)
{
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

    struct rate_state *state = bpf_map_lookup_elem(&rates, &ip_addr);
    struct ip_stats *ip_stat = bpf_map_lookup_elem(&ip_stats, &ip_addr);
    __u64 now = bpf_ktime_get_ns();

    if (!state) {
        struct rate_state initial_state = {
            .passed_in_window = 0,
            .window_start_ns = now,
        };

        bpf_map_update_elem(&rates, &ip_addr, &initial_state, BPF_NOEXIST);

        state = bpf_map_lookup_elem(&rates, &ip_addr);

        if (!state) {
            return XDP_PASS;
        }
    }

    if (ip_stat == 0) {
        struct ip_stats initial_ip_stats = {
            .dropped = 0,
            .passed = 0,
        };

        bpf_map_update_elem(&ip_stats, &ip_addr, &initial_ip_stats, BPF_NOEXIST);

        ip_stat = bpf_map_lookup_elem(&ip_stats, &ip_addr);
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

char LICENSE[] SEC("license") = "GPL";