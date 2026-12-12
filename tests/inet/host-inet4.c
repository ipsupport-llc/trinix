/* Compile the guest module with host stand-ins for the kernel services. */
#include <stdlib.h>
#include <string.h>
#include "../../os/modules/inet4.c"

extern void guest_frame_out(const unsigned char *frame, int len);
extern void require_failed(const char *expr, int line);
#define REQUIRE(expr) do { if (!(expr)) require_failed(#expr, __LINE__); } while (0)

static struct netdev eth = { .mtu = 1500 };
static struct socket udp = { .type = SOCK_DGRAM }, stream = { .type = SOCK_STREAM };
static struct proc process;
struct proc *cur = &process;
long tcp_max_conns = 4, tcp_conns, ip_forwarding;

long clock_ms(void) { return 1000; }
long krandom(void) { return 0x62ebe546; } /* guest ISS from the captured HTTP handshake */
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

struct netdev *netdev_get(int i) { return i == 1 ? &eth : NULL; }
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

long net_send_eth(int i, u8 *mac, long type, u8 *payload, long n)
{
    u8 f[ETH_MAXFRAME] = {0};
    REQUIRE(i == 1 && n + ETH_HLEN <= sizeof f);
    memcpy(f, mac, 6);
    memcpy(f + 6, eth.mac, 6);
    put16(f + 12, type);
    memcpy(f + ETH_HLEN, payload, n);
    guest_frame_out(f, n + ETH_HLEN < 60 ? 60 : (int)n + ETH_HLEN);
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

void guest_frame_in(u8 *f, int n) { ip_rx(1, f, n); }

void guest_start(long addr, long gw_ip, const u8 *mac, const u8 *gw_mac)
{
    REQUIRE(mod_init() == 0);
    ifc[1].addr = addr;
    ifc[1].mask = 0xffffff00L;
    memcpy(eth.mac, mac, 6);
    u8 peer[6];
    memcpy(peer, gw_mac, 6);
    arp_learn(1, gw_ip, peer, 1);
}

void guest_udp_send(long dst, int port, u8 *data, long n)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
    a.sin_addr.s_addr = htonl(dst);
    REQUIRE(ops.create(&udp) == 0);
    REQUIRE(ops.bind(&udp, (char *)&(struct sockaddr_in){ .sin_family = AF_INET,
            .sin_port = htons(49153) }, sizeof a) == 0);
    ipid = 317;
    REQUIRE(ops.send(&udp, data, n, (char *)&a, sizeof a) == n);
}

long guest_udp_recv(u8 *data, long n, int peek)
{
    char from[SOCKADDR_MAX];
    long len;
    return ops.recv(&udp, data, n, from, &len, peek ? MSG_PEEK : 0);
}

void guest_tcp_start(long dst, int port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(49154) };
    REQUIRE(ops.create(&stream) == 0);
    REQUIRE(ops.bind(&stream, (char *)&a, sizeof a) == 0);
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(dst);
    ipid = 0x236;
    REQUIRE(ops.connect(&stream, (char *)&a, sizeof a) == -EINPROGRESS);
}

void guest_tcp_connected(void)
{
    struct tcb *t = tcb(&stream);
    REQUIRE(t->state == ESTAB && t->snd_shift == 1 && t->rcv_shift == 1);
    REQUIRE(t->snd_wnd == 65535); /* the SYN-ACK's window is unscaled */
}

long guest_tcp_recv(u8 *data, long n) { return ops.recv(&stream, data, n, NULL, NULL, 0); }

void guest_stop(void)
{
    ops.close(&udp);
    ops.close(&stream);
    tables_free();
}
