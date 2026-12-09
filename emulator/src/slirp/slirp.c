/* slirp.c - the gateway behind the NIC: ARP, IPv4, ICMP echo, UDP NAT
 * and DNS (docs/NET.md). TCP is in tcp.c. Everything here runs under
 * the caller's lock, either for a frame the guest sent or after poll(). */
#include "slirp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef double ip4_time;

#define FRAG_COPY(d, s, n) memcpy(d, s, n)
#define FRAG_ZERO(d, n) memset(d, 0, n)
#include "../../../os/modules/inet4/frag.h"

static const uint8_t gw_mac[6] = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };
static const uint8_t guest_mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };

#define UDP_IDLE_MS 120000
#define UDP_MAX     64                /* UDP and ICMP mappings */

/* a host datagram socket: UDP for one guest source port (DNS apart),
 * or ICMP for one guest echo id */
struct Udp {
    Udp     *next;
    int      fd, kind, dns;
    uint16_t gport;                   /* UDP: the guest's port; ICMP: its echo id */
    double   used;
};

double slirp_now(void) { return host_now_ms(); }

uint32_t csum_add(uint32_t sum, const uint8_t *p, int n)
{
    for (int i = 0; i + 1 < n; i += 2) sum += get16(p + i);
    if (n & 1) sum += (uint32_t)p[n - 1] << 8;
    return sum;
}

uint16_t csum_fold(uint32_t sum)
{
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (uint16_t)~sum;
}

uint32_t csum_pseudo(uint32_t src, uint32_t dst, int proto, int len)
{
    return (src >> 16) + (src & 0xffff) + (dst >> 16) + (dst & 0xffff) + (uint32_t)proto + (uint32_t)len;
}

void host_addr(Slirp *s, uint32_t ip, uint16_t port, void *sa)
{
    struct sockaddr_in *a = sa;
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
#ifdef __APPLE__
    a->sin_len = sizeof *a;
#endif
    if (ip == GW_IP) ip = LOOP_IP;
    else if (ip == DNS_IP) { ip = s->dns; if (port == 53) port = s->dnsport; }
    a->sin_addr.s_addr = htonl(ip);
    a->sin_port = htons(port);
}

/* ---------- frames out ---------- */

static void eth_out(Slirp *s, const uint8_t *dst, int type, const uint8_t *pl, int len)
{
    uint8_t f[FRAME_MAX];
    if (len > FRAME_MAX - 14) return;
    memcpy(f, dst, 6);
    memcpy(f + 6, gw_mac, 6);
    put16(f + 12, (uint32_t)type);
    memcpy(f + 14, pl, (size_t)len);
    len += 14;
    if (len < FRAME_MIN) { memset(f + len, 0, (size_t)(FRAME_MIN - len)); len = FRAME_MIN; }
    s->out(s->ctx, f, len);
}

struct ipout_ctx { Slirp *s; uint32_t dst; };

static long ipout_emit(void *v, const unsigned char *p, long n)
{
    struct ipout_ctx *c = v;
    static const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
    eth_out(c->s, c->dst == UINT32_MAX ? broadcast : c->s->gmac, 0x0800, p, (int)n);
    return n;
}

void ip_out(Slirp *s, uint32_t src, uint32_t dst, int proto, uint8_t *pl, int len)
{
    uint8_t ip[IP4_MAX], out[FRAME_MAX - 14];
    if (len > IP4_MAX - 20) return;
    memset(ip, 0, 20);
    ip[0] = 0x45;
    put16(ip + 2, (uint32_t)(len + 20));
    put16(ip + 4, s->ipid++);
    ip[8] = 64;
    ip[9] = (uint8_t)proto;
    put32(ip + 12, src);
    put32(ip + 16, dst);
    if (proto == 1) {
        put16(pl + 2, 0);
        put16(pl + 2, csum_fold(csum_add(0, pl, len)));
    } else {
        int at = proto == 6 ? 16 : 6;
        put16(pl + at, 0);
        uint16_t c = csum_fold(csum_add(csum_pseudo(src, dst, proto, len), pl, len));
        put16(pl + at, proto == 17 && c == 0 ? 0xffff : c);
    }
    memcpy(ip + 20, pl, (size_t)len);
    struct ipout_ctx c = { s, dst };
    if (len + 20 <= (int)sizeof out) {
        put16(ip + 10, csum_fold(csum_add(0, ip, 20)));
        ipout_emit(&c, ip, len + 20);
    } else ip4_fragment(ip, len + 20, sizeof out, out, ipout_emit, &c);
}

/* ---------- ARP ---------- */

static void arp_input(Slirp *s, const uint8_t *a, int len)
{
    if (len < 28 || get16(a) != 1 || get16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4) return;
    uint32_t tip = get32(a + 24);
    if (get16(a + 6) != 1 || (tip != GW_IP && tip != DNS_IP)) return;
    uint8_t r[28];
    put16(r, 1);
    put16(r + 2, 0x0800);
    r[4] = 6; r[5] = 4;
    put16(r + 6, 2);
    memcpy(r + 8, gw_mac, 6);
    put32(r + 14, tip);
    memcpy(r + 18, a + 8, 6);
    memcpy(r + 24, a + 14, 4);
    eth_out(s, a + 8, 0x0806, r, 28);
}

/* ---------- UDP and ICMP mappings ---------- */

static Udp *map_get(Slirp *s, int kind, uint16_t gport, int dns)
{
    Udp *u;
    int n = 0;
    for (u = s->udp; u; u = u->next, n++)
        if (u->kind == kind && u->gport == gport && u->dns == dns && u->fd >= 0) {
            u->used = slirp_now();
            return u;
        }
    if (n >= UDP_MAX) return NULL;
    /* ICMP: an unprivileged datagram socket (macOS, Linux); a host
     * without them (Windows) answers no ping */
    int fd = sock_open(SOCK_DGRAM, kind == K_ICMP ? IPPROTO_ICMP : 0);
    if (fd < 0) return NULL;
    if (kind == K_UDP) {
        /* BSD limits each sendto to SO_SNDBUF (9 KiB by default on macOS).
         * Keep smaller datagrams working if the host refuses a larger buffer. */
        int size;
        host_socklen len = sizeof size;
        if (!getsockopt(fd, SOL_SOCKET, SO_SNDBUF, (void *)&size, &len) &&
            size < IP4_MAX - 28) {
            size = IP4_MAX - 28;
            setsockopt(fd, SOL_SOCKET, SO_SNDBUF, (const void *)&size, sizeof size);
        }
    }
    sock_nonblock(fd);
    u = calloc(1, sizeof *u);
    u->fd = fd;
    u->kind = kind;
    u->gport = gport;
    u->dns = dns;
    u->used = slirp_now();
    u->next = s->udp;
    s->udp = u;
    s->changed = 1;
    return u;
}

static void icmp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *m, int len)
{
    if (len < 8 || m[0] != 8) return;          /* echo requests only */
    if (dst == GW_IP || dst == DNS_IP) {
        uint8_t r[IP4_MAX - 20];
        memcpy(r, m, (size_t)len);
        r[0] = 0;
        ip_out(s, dst, src, 1, r, len);
        return;
    }
    Udp *u = map_get(s, K_ICMP, get16(m + 4), 0);
    struct sockaddr_in a;
    if (!u) return;
    host_addr(s, dst, 0, &a);
    sendto(u->fd, (const void *)m, (size_t)len, 0, (struct sockaddr *)&a, sizeof a);
}

static void udp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *d, int len)
{
    if (len < 8 || get16(d + 4) < 8 || get16(d + 4) > len) return;
    if (get16(d + 2) == 67 && (dst == GW_IP || dst == UINT32_MAX)) {
        if (get16(d) == 68) dhcp_input(s, src, dst, d + 8, get16(d + 4) - 8);
        return;
    }
    if (dst == UINT32_MAX) return;
    int dns = dst == DNS_IP;
    if (dns && (get16(d + 2) != 53 || !s->dns)) return;
    Udp *u = map_get(s, K_UDP, get16(d), dns);
    struct sockaddr_in a;
    if (!u) return;
    host_addr(s, dst, get16(d + 2), &a);
    sendto(u->fd, (const void *)(d + 8), (size_t)(get16(d + 4) - 8), 0, (struct sockaddr *)&a, sizeof a);
}

/* a datagram arrived on a mapping's host socket */
static void map_event(Slirp *s, Udp *u)
{
    uint8_t b[IP4_MAX + IP4_HMAX + 1];
    uint8_t *data = b + 8;
    struct sockaddr_in a;
    for (int k = 0; k < 16; k++) {
        host_socklen al = sizeof a;
        ssize_t n = recvfrom(u->fd, (void *)data, sizeof b - 8, 0, (struct sockaddr *)&a, &al);
        if (n < 0) return;
        uint32_t from = ntohl(a.sin_addr.s_addr);
        uint8_t *m = data;
        u->used = slirp_now();
        if (u->kind == K_ICMP) {
            /* macOS hands over the IP header too, Linux does not */
            if (n >= 20 && (data[0] & 0xf0) == 0x40) {
                int h = (data[0] & 15) * 4;
                if (h < 20 || h > n) continue;
                m += h;
                n -= h;
            }
            if (n < 8 || n > IP4_MAX - 20 || m[0] != 0) continue;
            put16(m + 4, u->gport);            /* Linux rewrites the id */
            ip_out(s, from, GUEST_IP, 1, m, (int)n);
            continue;
        }
        if (n > IP4_MAX - 28) continue;
        uint16_t port = ntohs(a.sin_port);
        if (u->dns) { from = DNS_IP; port = 53; }
        else if (from == LOOP_IP) from = GW_IP;
        put16(b, port);
        put16(b + 2, u->gport);
        put16(b + 4, (uint32_t)(n + 8));
        ip_out(s, from, GUEST_IP, 17, b, (int)n + 8);
    }
}

/* ---------- IPv4 ---------- */

static void ip_input(Slirp *s, const uint8_t *p, int len)
{
    if (len < 20 || p[0] >> 4 != 4) return;
    int hl = (p[0] & 15) * 4, tl = get16(p + 2);
    if (hl < 20 || tl < hl || tl > len) return;
    if (csum_fold(csum_add(0, p, hl)) != 0) return;

    uint32_t src = get32(p + 12), dst = get32(p + 16);
    int proto = p[9];
    /* the subnet has only the gateway and the DNS address in it */
    if ((dst & 0xffffff00) == IP4(10, 0, 2, 0) && dst != GW_IP && dst != DNS_IP) return;
    if ((dst == UINT32_MAX && proto != 17) || (dst >> 28) == 14) return;
    int f = get16(p + 6);
    if (f & 0x8000) return;
    if (f & 0x3fff) {
        p = ip4_reass(s->reass, slirp_now(), 0, p, hl, tl - hl);
        if (!p) return;
        hl = (p[0] & 15) * 4;
        tl = get16(p + 2);
    }
    int n = tl - hl;
    const uint8_t *d = p + hl;
    switch (proto) {
    case 1:
        if (csum_fold(csum_add(0, d, n)) != 0) return;
        icmp_input(s, src, dst, d, n);
        break;
    case 17:
        if (n < 8) return;
        if (get16(d + 6) && csum_fold(csum_add(csum_pseudo(src, dst, 17, n), d, n)) != 0) return;
        udp_input(s, src, dst, d, n);
        break;
    case 6:
        if (n < 20 || csum_fold(csum_add(csum_pseudo(src, dst, 6, n), d, n)) != 0) return;
        tcp_input(s, src, dst, d, n);
        break;
    }
}

int slirp_input(Slirp *s, const uint8_t *f, int len)
{
    s->changed = 0;
    if (len < 14) return 0;
    if (!(f[6] & 1)) memcpy(s->gmac, f + 6, 6);
    switch (get16(f + 12)) {
    case 0x0806: arp_input(s, f + 14, len - 14); break;
    case 0x0800: ip_input(s, f + 14, len - 14); break;
    }
    return s->changed;
}

/* ---------- the poll set ---------- */

int slirp_fds(Slirp *s, struct pollfd *pfd, int max, int *timeout_ms)
{
    if (max > s->pmax) {
        s->pobj = realloc(s->pobj, (size_t)max * sizeof *s->pobj);
        s->pkind = realloc(s->pkind, (size_t)max * sizeof *s->pkind);
        s->pmax = max;
    }
    double now = slirp_now(), next = now + 1000;
    int n = 0;
    for (Udp **pu = &s->udp; *pu; ) {
        Udp *u = *pu;
        if (now - u->used > UDP_IDLE_MS) { sock_close(u->fd); *pu = u->next; free(u); continue; }
        if (n < max) {
            pfd[n].fd = u->fd;
            pfd[n].events = POLLIN;
            pfd[n].revents = 0;
            s->pobj[n] = u;
            s->pkind[n++] = u->kind;
        }
        pu = &u->next;
    }
    n = tcp_fds(s, pfd, max, n, &next);
    double t = next - now;
    *timeout_ms = t < 0 ? 0 : t > 1000 ? 1000 : (int)t + 1;
    return n;
}

void slirp_poll(Slirp *s, struct pollfd *pfd, int n)
{
    for (int i = 0; i < n; i++) {
        if (!pfd[i].revents) continue;
        if (s->pkind[i] == K_UDP || s->pkind[i] == K_ICMP) map_event(s, s->pobj[i]);
        else tcp_event(s, s->pobj[i], s->pkind[i], pfd[i].revents);
    }
    double now = slirp_now();
    ip4_expire(s->reass, now);
    tcp_timers(s, now);
}

/* ---------- setup ---------- */

/* the host's first IPv4 resolver (host_dns: /etc/resolv.conf, or the
 * network settings on Windows); $TRIVM_DNS=ip:port overrides it (the
 * tests use it) */
static void find_dns(Slirp *s)
{
    char ip[64];
    const char *e = getenv("TRIVM_DNS");
    struct in_addr a;
    s->dnsport = 53;
    if (e) {
        int port = 53;
        if (sscanf(e, "%63[0-9.]:%d", ip, &port) >= 1 && inet_pton(AF_INET, ip, &a) == 1) {
            s->dns = ntohl(a.s_addr);
            s->dnsport = (uint16_t)port;
        }
        return;
    }
    uint32_t dns;
    if (host_dns(&dns)) s->dns = dns;
}

Slirp *slirp_new(slirp_out_fn out, void *ctx, int *fwd, int nfwd)
{
    Slirp *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->reass = calloc(IP4_REASS, sizeof *s->reass);
    if (!s->reass) { free(s); return NULL; }
    s->out = out;
    s->ctx = ctx;
    memcpy(s->gmac, guest_mac, 6);
    s->eport = 49152;
    find_dns(s);
    s->lease_seconds = 3600;
    const char *lease = getenv("TRIVM_DHCP_LEASE");
    if (lease) {
        char *end;
        unsigned long n = strtoul(lease, &end, 10);
        if (end != lease && !*end && (n == 0 || (n >= 4 && n <= 86400)))
            s->lease_seconds = (uint32_t)n;
    }
    for (int i = 0; i < nfwd; i++) {
        int port = tcp_listen(s, fwd[2 * i], fwd[2 * i + 1]);
        if (!port) {
            fprintf(stderr, "trivm: -N %d:%d: cannot listen on 127.0.0.1:%d\n",
                    fwd[2 * i], fwd[2 * i + 1], fwd[2 * i]);
            slirp_free(s);
            return NULL;
        }
        fwd[2 * i] = port;
    }
    return s;
}

void slirp_free(Slirp *s)
{
    while (s->udp) { Udp *u = s->udp; s->udp = u->next; sock_close(u->fd); free(u); }
    tcp_free_all(s);
    free(s->reass);
    free(s->pobj);
    free(s->pkind);
    free(s);
}
