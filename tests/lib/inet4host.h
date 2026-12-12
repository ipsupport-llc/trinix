/* tests/lib/inet4host.h - inet4.c on the host, for host-side tests of
 * the IPv4 stack (tests/forward/host.c, tests/pf/host.c): stand-ins for
 * the kernel's functions, two Ethernet interfaces eth0 and eth1, and
 * net_send_eth catching what inet4 sends (nout frames in outdata). */
int printf(const char *fmt, ...);
#include <stdlib.h>
#include <string.h>
#include "../../os/modules/inet4.c"

static struct netdev eth[3] = {
    { 0 },
    { .name = "eth0", .mtu = 1500, .up = 1, .index = 1 },
    { .name = "eth1", .mtu = 1500, .up = 1, .index = 2 },
};
static struct proc process;
struct proc *cur = &process;
long tcp_max_conns = 4, tcp_conns, ip_forwarding;

long now_ms = 1000;
long clock_ms(void) { return now_ms; }
long krandom(void) { return 1; }
int jailed(void) { return 0; }
int jail_ip4(void) { return 0; }
char *frames_alloc(int n) { return calloc(n, PAGE); }
void frames_release(void *addr, long n) { (void)n; free(addr); }
void kmemcpy(void *d, void *s, long n) { memcpy(d, s, n); }
void kmemset(void *d, int v, long n) { memset(d, v, n); }
int kstrcmp(char *a, char *b) { return strcmp(a, b); }
void safestrcpy(char *d, char *s, long n) { if (n > 0) { strncpy(d, s, (size_t)n - 1); d[n - 1] = 0; } }
void sock_wakeup(struct socket *s) { (void)s; }

int copyin(struct proc *p, char *dst, long va, long n)
{
    (void)p;
    memcpy(dst, (void *)va, n);
    return 0;
}

int copyout(struct proc *p, long va, char *src, long n)
{
    (void)p;
    memcpy((void *)va, src, n);
    return 0;
}

/* the kernel's lets the lock go; one thread here */
void sock_close_now(struct socket *s) { (void)s; }
long sock_ring_copy(struct socket *s, long va, u8 *ring, long cap, long at, long n, int out)
{
    (void)s;
    long k = n < cap - at ? n : cap - at;
    if (out) { memcpy((void *)va, ring + at, k); memcpy((char *)va + k, ring, n - k); }
    else { memcpy(ring + at, (void *)va, k); memcpy(ring, (char *)va + k, n - k); }
    return 0;
}

struct netdev *netdev_get(int i) { return i == 1 || i == 2 ? &eth[i] : NULL; }
int net_register_family(int af, struct sockops *s) { (void)af; (void)s; return 0; }
int net_unregister_family(int af) { (void)af; return 0; }
int net_register_proto(long type, void (*rx)(int, u8 *, long))
{
    (void)type;
    (void)rx;
    return 0;
}
void net_unregister_proto(long type) { (void)type; }

long get16(const u8 *p) { return p[0] * 256 + p[1]; }
long get32(u8 *p) { return get16(p) * 65536 + get16(p + 2); }
void put16(u8 *p, long v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
void put32(u8 *p, long v) { put16(p, v >> 16); put16(p + 2, v); }
long net_csum(u8 *p, long n, long sum)
{
    for (long i = 0; i < n; i += 2)
        sum += i + 1 < n ? get16(p + i) : p[i] * 256;
    return sum;
}
long net_csum_fold(long sum)
{
    while (sum > 65535) sum = (sum & 65535) + (sum >> 16);
    return 65535 - sum;
}

#define MAXOUT 8
static int nout, outif[MAXOUT];
static long outlen[MAXOUT];
static u8 outdata[MAXOUT][1600];

long net_send_eth(int i, u8 *mac, long type, u8 *payload, long n)
{
    (void)mac;
    if (type != ETH_IP || nout >= MAXOUT || n > (long)sizeof outdata[0]) return -1;
    outif[nout] = i;
    outlen[nout] = n;
    memcpy(outdata[nout], payload, n);
    nout++;
    return n;
}

long net_send_eth_room(int i, u8 *mac, long type, u8 *payload, long n)
{
    return net_send_eth(i, mac, type, payload, n);
}

static u8 lo_slot[ETH_HLEN + 65536];
u8 *lo_txbuf(void) { return lo_slot; }
void lo_txdone(void) {}
u8 *net_txbuf(int ifindex) { (void)ifindex; return 0; }   /* no device sends from buffers of its own here */
int net_rx_csum, net_rx_wrote;

