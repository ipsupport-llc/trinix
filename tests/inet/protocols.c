/* Host tests of the reassembly and TCP option code used by both stacks. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../emulator/src/slirp/slirp.h"

typedef long ip4_time;

#define FRAG_COPY(d, s, n) memcpy(d, s, n)
#define FRAG_ZERO(d, n) memset(d, 0, n)
#include "../../os/modules/inet4/frag.h"
#include "../../os/modules/inet4/window.h"

static struct ip4_frag table[IP4_REASS];
static uint8_t packet[IP4_MAX];

static uint8_t *fragment(long now, int iface, int id, int hl, int off, int len, int more, int value)
{
    memset(packet, 0, (size_t)hl);
    packet[0] = 0x40 + hl / 4;
    packet[9] = 17;
    put16(packet + 4, (uint32_t)id);
    put16(packet + 6, (uint32_t)(off / 8 + (more ? 8192 : 0)));
    memset(packet + hl, value, (size_t)len);
    return ip4_reass(table, now, iface, packet, hl, len);
}

static void reassembly(void)
{
    uint8_t *ip;
    assert(!fragment(0, 1, 1, 20, 16, 3, 0, 3));
    assert(!fragment(1, 1, 1, 24, 0, 8, 1, 1));
    assert(!fragment(2, 1, 1, 24, 0, 8, 1, 1));
    assert(!fragment(3, 2, 1, 20, 8, 8, 1, 9));
    ip = fragment(4, 1, 1, 20, 8, 8, 1, 2);
    assert(ip && ip[0] == 0x46 && get16(ip + 2) == 43 && !get16(ip + 6));
    for (int i = 0; i < 19; i++) assert(ip[24 + i] == i / 8 + 1);
    memset(table, 0, sizeof table);

    /* Duplicate bytes do not advance coverage. Conflicts quarantine the
     * key, even if the first fragment is retransmitted before expiry. */
    assert(!fragment(0, 1, 1, 20, 0, 16, 1, 7));
    assert(!fragment(1, 1, 1, 20, 8, 8, 1, 7));
    assert(!fragment(2, 1, 1, 20, 8, 8, 1, 9));
    assert(!fragment(3, 1, 1, 20, 16, 8, 0, 7));
    assert(!fragment(4, 1, 1, 20, 0, 16, 1, 7));
    assert(!fragment(IP4_REASS_MS, 1, 1, 20, 16, 8, 0, 7));
    assert(fragment(IP4_REASS_MS + 1, 1, 1, 20, 0, 16, 1, 7));

    for (int i = 1; i <= IP4_REASS; i++)
        assert(!fragment(0, 1, i, 20, 0, 8, 1, 7));
    assert(!fragment(IP4_REASS_MS - 1, 1, 1, 20, 0, 8, 1, 7));
    assert(!fragment(IP4_REASS_MS - 1, 1, IP4_REASS + 1, 20, 0, 8, 1, 7));
    for (int i = 0; i < IP4_REASS; i++) assert(table[i].id == i + 1);
    ip4_expire(table, IP4_REASS_MS);
    for (int i = 0; i < IP4_REASS; i++) assert(!table[i].until);
    assert(!fragment(IP4_REASS_MS, 1, 1, 20, 8, 8, 0, 7));
    assert(fragment(IP4_REASS_MS + 1, 1, 1, 20, 0, 8, 1, 7));

    assert(!fragment(0, 1, 1, 20, 0, 7, 1, 1));
    assert(!fragment(0, 1, 1, 20, IP4_MAX - 16, 8, 0, 1));
    assert(!table[0].until);
    for (int off = 0; off < IP4_MAX - 20; off += 1480) {
        int len = IP4_MAX - 20 - off;
        if (len > 1480) len = 1480;
        int more = off + len < IP4_MAX - 20;
        ip = fragment(0, 1, 1, 20, off, len, more, 2);
        if (more) assert(!ip);
        else assert(ip && get16(ip + 2) == IP4_MAX && ip[IP4_MAX - 1] == 2);
    }
    assert(!fragment(0, 1, 2, 20, 16, 8, 1, 1));
    assert(!fragment(1, 1, 2, 20, 8, 8, 0, 1));   /* final length contradicts coverage */
    assert(table[0].rejected);
    puts("ok   IPv4 reassembly order, duplicates, overlap, size, slots and timeout");
}

static void windows(void)
{
    uint8_t seg[32] = {0};
    int shift;
    assert(tcp_syn_opts(seg, 20, 1460, &shift) == 536 && shift == -1);
    seg[20] = 2;
    seg[21] = 4;
    put16(seg + 22, 1500);
    tcp_write_ws(seg + 24);
    assert(tcp_syn_opts(seg, 28, 1460, &shift) == 1460 && shift == 1);
    assert(tcp_syn_opts(seg, 27, 1460, &shift) == 1460 && shift == -1);
    seg[27] = 0;
    tcp_syn_opts(seg, 28, 1460, &shift);
    assert(shift == 0);                            /* an offer of zero still negotiates */
    seg[27] = 255;
    tcp_syn_opts(seg, 28, 1460, &shift);
    assert(shift == 14);
    assert(tcp_win_decode(65535, shift, 0) == 1073725440);
    assert(tcp_win_decode(65535, shift, 1) == 65535);
    assert(tcp_win_encode(TCP_WS_BUF, TCP_WS_SHIFT, 1) == 65535);
    assert(tcp_win_encode(50000, TCP_WS_SHIFT, 1) == 50000);
    assert(tcp_win_encode(TCP_WS_BUF, 0, 0) == 65535);
    long field = tcp_win_encode(100001, TCP_WS_SHIFT, 0);
    assert(field == 50000 && tcp_win_decode(field, TCP_WS_SHIFT, 0) == 100000);
    assert(tcp_win_encode(1, TCP_WS_SHIFT, 0) == 0);
    puts("ok   TCP window option, missing and malformed options, clamp and SYN windows");
}

static uint8_t frag_scratch[1500], frag_out[3][1500];
static long frag_len[3];
static int nfrag_out;

static long collect_fragment(void *ctx, const unsigned char *p, long n)
{
    (void)ctx;
    assert(nfrag_out < 3 && n <= (long)sizeof frag_out[0]);
    memcpy(frag_out[nfrag_out], p, (size_t)n);
    frag_len[nfrag_out++] = n;
    return n;
}

static void fragmentation(void)
{
    memset(packet, 0, 20);
    packet[0] = 0x45;
    put16(packet + 2, 3000);
    for (int i = 20; i < 3000; i++) packet[i] = (uint8_t)i;
    nfrag_out = 0;
    assert(ip4_fragment(packet, 3000, 1500, frag_scratch, collect_fragment, 0) == 3000);
    assert(nfrag_out == 3);
    assert(frag_len[0] == 1500 && frag_len[1] == 1500 && frag_len[2] == 40);
    for (int i = 0; i < 3; i++) {
        int bits = get16(frag_out[i] + 6);
        assert(bits % 8192 * 8 == i * 1480);
        assert((bits / 8192 % 2) == (i < 2));
        assert(frag_out[i][20] == (uint8_t)(20 + i * 1480));
    }
    puts("ok   IPv4 fragmentation lengths, offsets, flags and payload order");
}

int main(void)
{
    reassembly();
    fragmentation();
    windows();
    return 0;
}
