/* inet4 - IPv4 as a kernel module: ARP, IP, ICMP, UDP, TCP and the
 * AF_INET sockets (docs/NET.md "inet4.ko").
 *
 * The core (os/kernel/net.c) knows nothing of IP; this module registers
 * the ethertypes 0x0800 and 0x0806 and the family AF_INET. Addresses
 * are numbers (a.b.c.d = a*2^24 + b*2^16 + c*2^8 + d); host and network
 * order are the same thing here, so htons and htonl do nothing.
 *
 * Limits: IP options are ignored. TCP has no out-of-order queue,
 * SACK or congestion control. Packets to 127/8 and to our own addresses
 * go out on the core's loopback device, lo (127.0.0.1/8, no ARP).
 *
 * The parts: this file (addresses and sockets), inet4/ip.h (ARP, IP,
 * ICMP), inet4/udp.h (UDP and raw sockets), inet4/tcp.h (TCP).
 */
#include "../kernel/kernel.h"
#include "../kernel/net.h"
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <net/pfvar.h>

#define ETH_IP   0x0800
#define ETH_ARP  0x0806
#define M32      4294967296
#define BCAST    4294967295
#define LOOPNET  2130706432                     /* 127.0.0.0 */

/* ioctls of the family */
#define SIOCGIFADDR    0x8915
#define SIOCSIFADDR    0x8916
#define SIOCGIFNETMASK 0x891b
#define SIOCSIFNETMASK 0x891c
#define SIOCSRTGW      0x89F1                   /* trinix: the default gateway */
#define SIOCGRTGW      0x89F2
#define SIOCGSOCKTAB   0x89F3                   /* trinix: one socket, for netstat */
#define SIOCDHCP       0x89F4
#define SIOCADDRT      0x89F5                   /* trinix: static routes */
#define SIOCDELRT      0x89F6
#define SIOCGRTAB      0x89F7                   /* entry v[0], then dest/mask/gw/ifindex/flags */
#define SIOCGIPSTATS   0x89F8                   /* trinix: the forwarding counters */
#define SIOCDHCPD      0x89F9                   /* a DHCP server's socket on one interface */

#define RTF_CONNECTED 1
#define RTF_STATIC    2
#define RTF_DEFAULT   4

#define NRT 16
static struct ifc { long addr, mask; } ifc[NNETDEV + 1];
static struct rtent { int used, ifindex; long dest, mask, gateway; } rt[NRT];
static long ipid = 1;
static struct sockops ops;
static long frames_for(long size) { return (size + PAGE - 1) / PAGE; }

static long sockport(struct socket *s);
static void sin_put(char *a, long *alen, long addr, long port)
{
    struct sockaddr_in sa;
    kmemset((char *)&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);          /* the user's sockaddr is in network order */
    sa.sin_addr.s_addr = htonl((in_addr_t)addr);
    kmemcpy(a, (char *)&sa, sizeof sa);
    *alen = sizeof sa;
}

static int sin_get(char *a, long alen, long *addr, long *port)
{
    struct sockaddr_in sa;
    if (alen < sizeof sa) return -EINVAL;
    kmemcpy((char *)&sa, a, sizeof sa);
    if (sa.sin_family != AF_INET) return -EAFNOSUPPORT;
    *port = ntohs(sa.sin_port);                   /* the kernel's numbers are host order */
    *addr = (long)ntohl(sa.sin_addr.s_addr);
    if (*port < 0 || *port > 65535 || *addr < 0 || *addr > BCAST) return -EINVAL;
    return 0;
}

static long netpart(long a, long mask) { return a - a % (M32 - mask); }
static long netbcast(long a, long mask) { return netpart(a, mask) + (M32 - 1 - mask); }

static int mask_ok(long mask)
{
    if (mask < 0 || mask > BCAST) return 0;
    long host = M32 - mask;                 /* contiguous: a power of two */
    if (host == M32) return 1;
    for (long p = 1; p <= M32 / 2; p *= 2) if (host == p) return 1;
    return 0;
}

static int is_loopnet(long a) { return netpart(a, 4278190080) == LOOPNET; }
static int is_mcast(long a) { return a / 268435456 == 14; }        /* 224/4 */

static int is_local(long a)
{
    if (is_loopnet(a)) return 1;
    for (int i = 1; i <= NNETDEV; i++) if (ifc[i].addr && ifc[i].addr == a) return 1;
    return 0;
}

static int is_bcast(long a)
{
    if (a == BCAST) return 1;
    for (int i = 1; i <= NNETDEV; i++)
        if (ifc[i].addr && ifc[i].mask != BCAST && mask_ok(ifc[i].mask) && a == netbcast(ifc[i].addr, ifc[i].mask))
            return 1;
    return 0;
}

static int is_lo(int i)
{
    struct netdev *d = netdev_get(i);
    return d && (d->flags & IFF_LOOPBACK);
}

static int lo_index(void)
{
    for (int i = 1; i <= NNETDEV; i++) if (is_lo(i)) return i;
    return 0;
}

static int rt_find(long dest, long mask)
{
    for (int i = 0; i < NRT; i++)
        if (rt[i].used && rt[i].dest == dest && rt[i].mask == mask) return i;
    return -1;
}

/* the interface whose connected subnet holds the route's gateway */
static int rt_resolve(struct rtent *e, long *hop)
{
    if (!e->gateway) return -ENETUNREACH;
    if (e->ifindex) {
        int i = e->ifindex;
        if (!ifc[i].addr || !netdev_get(i) || is_lo(i) ||
            netpart(e->gateway, ifc[i].mask) != netpart(ifc[i].addr, ifc[i].mask)) return -ENETUNREACH;
        *hop = e->gateway;
        return i;
    }
    for (int i = 1; i <= NNETDEV; i++)
        if (ifc[i].addr && netdev_get(i) && !is_lo(i) &&
            netpart(e->gateway, ifc[i].mask) == netpart(ifc[i].addr, ifc[i].mask)) {
            *hop = e->gateway;
            return i;
        }
    return -ENETUNREACH;
}

static int rt_add(long dest, long mask, long gateway, int ifindex)
{
    if (dest < 0 || dest > BCAST || gateway <= 0 || gateway > BCAST || !mask_ok(mask) ||
        is_loopnet(gateway) || is_mcast(gateway) || is_bcast(gateway)) return -EINVAL;
    dest = netpart(dest, mask);
    if (rt_find(dest, mask) >= 0) return -EEXIST;
    int free = -1;
    for (int i = 0; i < NRT; i++) if (!rt[i].used) { free = i; break; }
    if (free < 0) return -ENOSPC;
    rt[free].used = 1;
    rt[free].dest = dest;
    rt[free].mask = mask;
    rt[free].gateway = gateway;
    rt[free].ifindex = ifindex;
    return 0;
}

static int rt_del(long dest, long mask)
{
    if (!mask_ok(mask)) return -EINVAL;
    int i = rt_find(netpart(dest, mask), mask);
    if (i < 0) return -ENOENT;
    rt[i].used = 0;
    return 0;
}

/* the old default-gateway ioctl is the default route in the table */
static int rt_set_default(long gateway)
{
    if (!gateway) { rt_del(0, 0); return 0; }
    int i = rt_find(0, 0);
    if (i >= 0) {
        if (gateway < 0 || gateway > BCAST || is_loopnet(gateway) || is_mcast(gateway) || is_bcast(gateway))
            return -EINVAL;
        rt[i].gateway = gateway;
        rt[i].ifindex = 0;
        return 0;
    }
    return rt_add(0, 0, gateway, 0);
}

static long rt_default_gw(void)
{
    int i = rt_find(0, 0);
    return i >= 0 ? rt[i].gateway : 0;
}

/* where a packet to dst goes: an ifindex (lo for our own addresses) or
 * an error; *hop is the next hop's address. Connected subnets are
 * implicit routes and win a tie; among the rest the longest prefix wins. */
static int route(long dst, long *hop)
{
    *hop = dst;
    if (is_local(dst)) return lo_index() ? lo_index() : -ENETUNREACH;
    long bestmask = -1, besthop = 0;
    int bestif = 0;
    for (int i = 1; i <= NNETDEV; i++)
        if (ifc[i].addr && netdev_get(i) && !is_lo(i) && mask_ok(ifc[i].mask) &&
            (dst == BCAST || netpart(dst, ifc[i].mask) == netpart(ifc[i].addr, ifc[i].mask)) &&
            ifc[i].mask > bestmask) {
            bestmask = ifc[i].mask;
            bestif = i;
        }
    for (int k = 0; k < NRT; k++)
        if (rt[k].used && rt[k].mask > bestmask && netpart(dst, rt[k].mask) == rt[k].dest) {
            long gw;
            int i = rt_resolve(&rt[k], &gw);
            if (i > 0) {
                bestmask = rt[k].mask;
                bestif = i;
                besthop = gw;
            }
        }
    if (!bestif) return -ENETUNREACH;
    *hop = besthop ? besthop : dst;
    return bestif;
}

/* the source address for packets to dst */
static long src_for(long dst)
{
    long hop;
    int i = route(dst, &hop);
    if (i > 0 && is_lo(i)) return netpart(dst, 4278190080) == LOOPNET ? LOOPNET + 1 : dst;
    return i > 0 ? ifc[i].addr : 0;
}

/* the packet filter (inet4/pf.h) as ip.h calls it */
static int pf_test(int dir, int ifindex, u8 *p, long n);
static int pf_on(void);
#include "inet4/ip.h"
#include "inet4/udp.h"
#include "inet4/tcp.h"
#include "inet4/pf.h"

static int pf_on(void) { return pf_enabled; }

/* netstat: entry i of TCP, then of the datagram sockets */
static char *tstates[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RECV", "ESTABLISHED", "FIN_WAIT1",
                           "FIN_WAIT2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };

/* the jail a TCP connection belongs to: its socket's, a not yet
 * accepted one's listener's, else the host's */
static int tcb_jid(struct tcb *t)
{
    if (t->sock) return t->sock->jid;
    if (t->parent && t->parent->sock) return t->parent->sock->jid;
    return 0;
}

static int socktab(long i, long *v)
{
    if (i < 0) return -1;
    if (i < ntcb) {
        struct tcb *t = tcb_at(i);
        if (t && cur->jid && tcb_jid(t) != cur->jid) t = 0;   /* a jail sees its own */
        v[0] = t ? IPPROTO_TCP : 0;
        if (!t) return 0;
        v[1] = t->state;
        v[2] = t->laddr; v[3] = t->lport; v[4] = t->raddr; v[5] = t->rport;
        v[6] = t->rlen; v[7] = t->slen;
        return 0;
    }
    i -= ntcb;
    if (i >= NDG) return -1;
    struct dpcb *d = &dgs[i];
    v[0] = d->used && (!cur->jid || (d->sock && d->sock->jid == cur->jid)) ? (d->raw ? 255 : IPPROTO_UDP) : 0;
    v[1] = 0;
    v[2] = d->laddr; v[3] = d->raw ? d->proto : d->lport; v[4] = d->raddr; v[5] = d->rport;
    v[6] = d->qn; v[7] = 0;
    return 0;
}

/* ---- the socket operations: by type ---- */

static int in_create(struct socket *s)
{
    int j = jail_ip4();                              /* a jail with ip4=disable: no AF_INET */
    if (j < 0) return j;
    if (s->type == SOCK_STREAM) return s->proto && s->proto != IPPROTO_TCP ? -EPROTONOSUPPORT : tcp_create(s);
    if (s->type == SOCK_DGRAM && s->proto == IPPROTO_ICMP)   /* ping, for anyone but a jail (a raw socket in all but name) */
        return jailed() ? -EPERM : dg_create(s, 1);
    if (s->type == SOCK_DGRAM) return s->proto && s->proto != IPPROTO_UDP ? -EPROTONOSUPPORT : dg_create(s, 0);
    if (cur->uid != 0 || jailed()) return -EPERM;   /* raw: root on the host */
    return dg_create(s, 1);
}

static int in_bind(struct socket *s, char *a, long alen)
{
    long addr, port;
    int r = sin_get(a, alen, &addr, &port);
    if (r < 0) return r;
    if (addr && !is_local(addr) && addr != BCAST) return -EADDRNOTAVAIL;
    if (port && port < 1024 && cur->uid != 0) return -EACCES;
    return s->type == SOCK_STREAM ? tcp_bind(s, addr, port) : dg_bind(s, addr, port);
}

static int in_connect(struct socket *s, char *a, long alen)
{
    long addr, port;
    int r = sin_get(a, alen, &addr, &port);
    if (r < 0) return r;
    return s->type == SOCK_STREAM ? tcp_connect(s, addr, port) : dg_connect(s, addr, port);
}

static long in_send(struct socket *s, u8 *buf, long n, char *a, long alen)
{
    long addr = 0, port = 0;
    if (a) { int r = sin_get(a, alen, &addr, &port); if (r < 0) return r; }
    return s->type == SOCK_STREAM ? tcp_send(s, buf, n) : dg_send(s, buf, n, a != 0, addr, port);
}

static long in_recv(struct socket *s, u8 *buf, long n, char *a, long *alen, long flags)
{
    return s->type == SOCK_STREAM ? tcp_recv(s, buf, n, flags) : dg_recv(s, buf, n, a, alen, flags);
}

static long in_send_user(struct socket *s, struct sockbuf *u, long n) { return tcp_send_user(s, u, n); }
static long in_recv_user(struct socket *s, struct sockbuf *u, long n, long flags) { return tcp_recv_user(s, u, n, flags); }

static long in_poll(struct socket *s) { return s->type == SOCK_STREAM ? tcp_poll(s) : dg_poll(s); }
static void in_close(struct socket *s) { if (s->type == SOCK_STREAM) tcp_close(s); else dg_close(s); }
static int in_shutdown(struct socket *s, int how) { return s->type == SOCK_STREAM ? tcp_shutdown(s, how) : 0; }
static int in_listen(struct socket *s, int backlog) { return s->type == SOCK_STREAM ? tcp_listen(s, backlog) : -EOPNOTSUPP; }
static int in_accept(struct socket *s, struct socket *ns) { return s->type == SOCK_STREAM ? tcp_accept(s, ns) : -EOPNOTSUPP; }

static int in_getname(struct socket *s, char *a, long *alen, int peer)
{
    if (s->type == SOCK_STREAM) return tcp_getname(s, a, alen, peer);
    return dg_getname(s, a, alen, peer);
}

static long in_ttl(struct socket *s)
{
    if (s->type == SOCK_STREAM) {
        struct tcb *t = tcb(s);
        return t ? t->ttl : 64;
    }
    return dpcb(s)->ttl;
}

/* The family's options: IP_TTL (1-255), IP_TOS (0-255, the whole byte);
 * TCP_NODELAY (TCP never waits for small segments anyway), TCP_MAXSEG
 * (get: the connection's segment size; set before connecting: a cap
 * on it), TCP_KEEPIDLE, TCP_KEEPINTVL, TCP_KEEPCNT; and of SOL_SOCKET
 * what needs the connection: SO_ERROR, SO_KEEPALIVE, SO_SNDBUF and
 * SO_RCVBUF (the fixed sizes), SO_ACCEPTCONN. Anything else is
 * ENOPROTOOPT, so net.c answers the socket's own options. */
static int in_setopt(struct socket *s, long level, long name, long val)
{
    struct tcb *t = s->type == SOCK_STREAM ? tcb(s) : 0;
    if (s->type == SOCK_STREAM && !t) return -ENOTCONN;
    if (level == IPPROTO_IP && (name == IP_TTL || name == IP_TOS)) {
        if (name == IP_TTL ? val < 1 || val > 255 : val < 0 || val > 255) return -EINVAL;
        if (t) { if (name == IP_TTL) t->ttl = val; else t->tos = val; }
        else if (name == IP_TTL) dpcb(s)->ttl = val;
        else dpcb(s)->tos = val;
        return 0;
    }
    if (level == IPPROTO_TCP && t) {
        switch (name) {
        case TCP_NODELAY: t->nodelay = val != 0; return 0;
        case TCP_MAXSEG:
            if (val < 88 || val > 65535) return -EINVAL;
            t->mss_cap = val;
            if (t->state >= ESTAB && t->mss > val) t->mss = val;
            return 0;
        case TCP_KEEPIDLE: if (val < 1 || val > 32767) return -EINVAL; t->ka_idle = val; tcp_schedule(t); return 0;
        case TCP_KEEPINTVL: if (val < 1 || val > 32767) return -EINVAL; t->ka_intvl = val; tcp_schedule(t); return 0;
        case TCP_KEEPCNT: if (val < 1 || val > 127) return -EINVAL; t->ka_cnt = val; return 0;
        }
        return -ENOPROTOOPT;
    }
    if (level == SOL_SOCKET && name == SO_KEEPALIVE && t) {
        t->keepalive = val != 0;
        t->ka_probes = 0;
        t->last_rx = clock_ms();
        tcp_schedule(t);
        return 0;
    }
    return -ENOPROTOOPT;
}

static int in_getopt(struct socket *s, long level, long name, long *v, long *n)
{
    struct tcb *t = s->type == SOCK_STREAM ? tcb(s) : 0;
    *n = 1;
    if (level == IPPROTO_IP && name == IP_TTL) { v[0] = in_ttl(s); return 0; }
    if (level == IPPROTO_IP && name == IP_TOS) { v[0] = t ? t->tos : s->type == SOCK_STREAM ? 0 : dpcb(s)->tos; return 0; }
    if (level == IPPROTO_TCP && t) {
        switch (name) {
        case TCP_NODELAY: v[0] = t->nodelay; return 0;
        case TCP_MAXSEG: v[0] = t->state >= ESTAB ? t->mss : t->mss_cap ? t->mss_cap : 536; return 0;
        case TCP_KEEPIDLE: v[0] = t->ka_idle; return 0;
        case TCP_KEEPINTVL: v[0] = t->ka_intvl; return 0;
        case TCP_KEEPCNT: v[0] = t->ka_cnt; return 0;
        }
        return -ENOPROTOOPT;
    }
    if (level == SOL_SOCKET) {
        switch (name) {
        case SO_ERROR:                           /* the pending error, given once */
            v[0] = t ? t->err : 0;
            if (t) t->err = 0;
            return 0;
        case SO_KEEPALIVE: v[0] = t ? t->keepalive : 0; return 0;
        case SO_SNDBUF: case SO_RCVBUF: v[0] = t ? tcp_bufsize(t) : NDQ * DGSMALL; return 0;
        case SO_ACCEPTCONN: v[0] = t && t->state == LISTEN; return 0;
        }
    }
    return -ENOPROTOOPT;
}

static int ifc_index(char *name)
{
    for (int i = 1; i <= NNETDEV; i++) {
        struct netdev *d = netdev_get(i);
        if (d && !kstrcmp(d->name, name)) return i;
    }
    return 0;
}

/* entry n of the route table for SIOCGRTAB: the connected routes,
 * then the static ones. The interface name goes in r.name. */
static int rt_list_entry(long n, struct ifreq *r)
{
    long k = n;
    for (int i = 1; i <= NNETDEV; i++) {
        struct netdev *d = netdev_get(i);
        if (!d || !ifc[i].addr || !mask_ok(ifc[i].mask)) continue;
        if (!k--) {
            r->v[0] = netpart(ifc[i].addr, ifc[i].mask);
            r->v[1] = ifc[i].mask;
            r->v[2] = 0;
            r->v[3] = i;
            r->v[4] = RTF_CONNECTED;
            r->v[5] = r->v[6] = r->v[7] = 0;
            safestrcpy(r->name, d->name, sizeof r->name);
            return 0;
        }
    }
    for (int i = 0; i < NRT; i++) {
        if (!rt[i].used) continue;
        if (!k--) {
            long gw;
            int out = rt[i].ifindex, resolved;
            if (!out && (resolved = rt_resolve(&rt[i], &gw)) > 0) out = resolved;
            r->v[0] = rt[i].dest;
            r->v[1] = rt[i].mask;
            r->v[2] = rt[i].gateway;
            r->v[3] = out;
            r->v[4] = RTF_STATIC | (!rt[i].mask ? RTF_DEFAULT : 0);
            r->v[5] = r->v[6] = r->v[7] = 0;
            struct netdev *d = netdev_get(out);
            if (d) safestrcpy(r->name, d->name, sizeof r->name);
            else r->name[0] = 0;
            return 0;
        }
    }
    return -ENOENT;
}

static long in_ioctl(struct socket *s, long req, long va)
{
    struct ifreq r;
    int i;
    if (pf_is_ioctl(req)) return pf_ioctl(req, va);        /* pfctl(8): structures of their own */
    if (copyin(cur, (char *)&r, va, sizeof r) < 0) return -EFAULT;
    r.name[sizeof r.name - 1] = 0;
    if (req == SIOCSRTGW || req == SIOCADDRT || req == SIOCDELRT ||
        req == SIOCSIFADDR || req == SIOCSIFNETMASK || req == SIOCDHCP || req == SIOCDHCPD)
        if (cur->uid != 0 || jailed()) return -EPERM;
    if (req == SIOCSRTGW) return rt_set_default(r.v[0]);
    if (req == SIOCADDRT) {
        int ifindex = r.name[0] ? ifc_index(r.name) : 0;
        if (r.name[0] && !ifindex) return -ENODEV;
        return rt_add(r.v[0], r.v[1], r.v[2], ifindex);
    }
    if (req == SIOCDELRT) return rt_del(r.v[0], r.v[1]);
    if (req == SIOCGRTAB) { if (rt_list_entry(r.v[0], &r) < 0) return -ENOENT; }
    else if (req == SIOCGIPSTATS) {
        r.v[0] = ipstat_forwarded;
        r.v[1] = ipstat_noroute;
        r.v[2] = ipstat_ttl;
        r.v[3] = r.v[4] = r.v[5] = r.v[6] = r.v[7] = 0;
    }
    else if (req == SIOCGRTGW) r.v[0] = rt_default_gw();
    else if (req == SIOCGSOCKTAB) { if (socktab(r.v[0], r.v) < 0) return -ENOENT; }
    else {
        if (!(i = ifc_index(r.name))) return -ENODEV;
        if (req == SIOCDHCP) return dg_dhcp_bind(s, i, 0);
        if (req == SIOCDHCPD) return dg_dhcp_bind(s, i, 1);
        if (req == SIOCGIFADDR) r.v[0] = ifc[i].addr;
        else if (req == SIOCGIFNETMASK) r.v[0] = ifc[i].mask;
        else if (req == SIOCSIFADDR) {
            ifc[i].addr = r.v[0];
            if (!ifc[i].mask) ifc[i].mask = 4294967040;   /* /24 until told */
            return 0;
        } else if (req == SIOCSIFNETMASK) {
            if (!mask_ok(r.v[0])) return -EINVAL;
            ifc[i].mask = r.v[0];
            return 0;
        }
        else return -ENOTTY;
    }
    return copyout(cur, va, (char *)&r, sizeof r) < 0 ? -EFAULT : 0;
}

static void in_tick(void)
{
    long now = clock_ms();
    net_take(&frag_lock, NET_INDEX);
    ip4_expire(reass, now);
    net_drop(&frag_lock);
    for (int i = 1; i <= NNETDEV; i++) {
        net_take(&neighbours[i].lock, NET_ARP);
        pend_expire(i, now);
        net_drop(&neighbours[i].lock);
    }
    tcp_tick();
    tcp_flush();                                /* a polled driver's held-back ACKs */
    static long pf_swept;
    if (pf_on() && now - pf_swept >= 1000) { pf_swept = now; pf_expire(now); }   /* a pass a second */
}

/* the big tables live in frames, not in the module's image: insmod
 * then copies (and the linker writes) only code and small data */
static long tframes, dframes, ipframes, rframes;


static void tables_free(void)
{
    pf_tables_free();
    if (slots) {
        for (long i = 0; i < ntcb; i++)
            if (slots[i].t) frames_release(slots[i].t, TCB_FRAMES);
        frames_release(slots, tframes);
    }
    if (dgs) frames_release(dgs, dframes);
    for (int i = 0; i < ncpu; i++) {
        if (work[i].data) frames_release(work[i].data, ipframes);
        work[i].data = 0;
    }
    if (reass) frames_release(reass, rframes);
    for (int ifindex = 1; ifindex <= NNETDEV; ifindex++)
        for (int i = 0; i < NPEND; i++) pend_clear(&pend[i]);
    reass = 0;
    slots = 0;
    dgs = 0;
    ntcb = 0;
}

long mod_init(void)
{
    tframes = frames_for(TCP_MAX_CONNS_CAP * sizeof(struct tcp_slot));
    dframes = frames_for(NDG * sizeof(struct dpcb));
    slots = (struct tcp_slot *)frames_alloc((int)tframes);
    ntcb = 0;
    tcp_conns = 0;
    dgs = (struct dpcb *)frames_alloc((int)dframes);
    ipframes = frames_for(3 * IP4_MAX + ETH_HLEN + NET_MAXFRAME);
    rframes = frames_for(IP4_REASS * sizeof(struct ip4_frag));
    for (int i = 0; i < ncpu; i++) {
        work[i].data = (u8 *)frames_alloc((int)ipframes);
        if (!work[i].data) { tables_free(); return -ENOMEM; }
        work[i].csum = -1;
    }
    reass = (struct ip4_frag *)frames_alloc((int)rframes);
    if (!slots || !dgs || !reass) { tables_free(); return -ENOMEM; }
    int lo = lo_index();
    if (lo && !ifc[lo].addr) { ifc[lo].addr = LOOPNET + 1; ifc[lo].mask = 4278190080; }
    ops.create = in_create;
    ops.bind = in_bind;
    ops.connect = in_connect;
    ops.listen = in_listen;
    ops.accept = in_accept;
    for (int i = 0; i < ncpu; i++) ops.dgbuf[i] = work[i].data + IP4_MAX;
    ops.dgmax = IP4_MAX;
    ops.send = in_send;
    ops.recv = in_recv;
#ifdef NET_BYTES
    ops.send_user = in_send_user;                 /* the core calls these for SOCK_STREAM only: TCP */
    ops.recv_user = in_recv_user;
#endif
    ops.poll = in_poll;
    ops.shutdown = in_shutdown;
    ops.close = in_close;
    ops.getname = in_getname;
    ops.ioctl = in_ioctl;
    ops.setopt = in_setopt;
    ops.getopt = in_getopt;
    ops.tick = in_tick;
    ops.flush = tcp_flush;
    long r = net_register_family(AF_INET, &ops);
    if (r < 0) { tables_free(); return r; }
    if ((r = net_register_proto(ETH_IP, ip_rx)) < 0) { net_unregister_family(AF_INET); tables_free(); return r; }
    if ((r = net_register_proto(ETH_ARP, arp_rx)) < 0) {
        net_unregister_proto(ETH_IP);
        net_unregister_family(AF_INET);
        tables_free();
        return r;
    }
    return 0;
}

long mod_exit(void)
{
    if (tcp_busy()) return -EBUSY;                /* connections still closing */
    long r = net_unregister_family(AF_INET);
    if (r < 0) return r;
    net_unregister_proto(ETH_IP);
    net_unregister_proto(ETH_ARP);
    tables_free();
    return 0;
}
