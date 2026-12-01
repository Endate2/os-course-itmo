#include <linux/bpf.h>

struct eth {
    unsigned char dst[6];
    unsigned char src[6];
    unsigned short type;
} __attribute__((packed));

__attribute__((section("xdp"), used))
enum xdp_action bad(struct xdp_md *ctx) {
    void *data = (void *)(long)ctx->data;
    struct eth *eth = data;

    if (eth->type == __builtin_bswap16(0x0800)) {
        return XDP_DROP;
    }

    return XDP_PASS;
}