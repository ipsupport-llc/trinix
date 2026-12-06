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

static struct ifc { long addr, mask; } ifc[NNETDEV + 1];
static long gateway;
static long ipid = 1;
static u8 obuf[ETH_MAXFRAME];                   /* the packet being built: IP header, payload */
static struct sockops ops;
static long frames_for(long size) { return (size + PAGE - 1) / PAGE; }

static long sockport(struct socket *s);
static void sin_put(char *a, long *alen, long addr, long port)
{
    struct sockaddr_in sa;
    kmemset((char *)&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = (int)port;
    sa.sin_addr.s_addr = addr;
    kmemcpy(a, (char *)&sa, sizeof sa);
    *alen = sizeof sa;
}

static int sin_get(char *a, long alen, long *addr, long *port)
{
    struct sockaddr_in sa;
    if (alen < sizeof sa) return -EINVAL;
    kmemcpy((char *)&sa, a, sizeof sa);
    if (sa.sin_family != AF_INET) return -EAFNOSUPPORT;
    if (sa.sin_port < 0 || sa.sin_port > 65535 ||
        sa.sin_addr.s_addr < 0 || sa.sin_addr.s_addr > BCAST) return -EINVAL;
    *port = sa.sin_port;
    *addr = sa.sin_addr.s_addr;
    return 0;
}

static long netpart(long a, long mask) { return a - a % (M32 - mask); }

static int is_local(long a)
{
    if (netpart(a, 4278190080) == LOOPNET) return 1;
    for (int i = 1; i <= NNETDEV; i++) if (ifc[i].addr && ifc[i].addr == a) return 1;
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

/* where a packet to dst goes: an ifindex (lo for our own addresses) or
 * an error; *hop is the next hop's address */
static int route(long dst, long *hop)
{
    *hop = dst;
    if (is_local(dst)) return lo_index() ? lo_index() : -ENETUNREACH;
    for (int i = 1; i <= NNETDEV; i++)
        if (ifc[i].addr && netdev_get(i) && !is_lo(i) &&
            (dst == BCAST || netpart(dst, ifc[i].mask) == netpart(ifc[i].addr, ifc[i].mask))) return i;
    if (!gateway) return -ENETUNREACH;
    for (int i = 1; i <= NNETDEV; i++)
        if (ifc[i].addr && netdev_get(i) && !is_lo(i) &&
            netpart(gateway, ifc[i].mask) == netpart(ifc[i].addr, ifc[i].mask)) {
            *hop = gateway;
            return i;
        }
    return -ENETUNREACH;
}

/* the source address for packets to dst */
static long src_for(long dst)
{
    long hop;
    int i = route(dst, &hop);
    if (i > 0 && is_lo(i)) return netpart(dst, 4278190080) == LOOPNET ? LOOPNET + 1 : dst;
    return i > 0 ? ifc[i].addr : 0;
}

#include "inet4/ip.h"
#include "inet4/udp.h"
#include "inet4/tcp.h"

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

static int ifc_index(char *name)
{
    for (int i = 1; i <= NNETDEV; i++) {
        struct netdev *d = netdev_get(i);
        if (d && !kstrcmp(d->name, name)) return i;
    }
    return 0;
}

static long in_ioctl(struct socket *s, long req, long va)
{
    struct ifreq r;
    int i;
    if (copyin(cur, (char *)&r, va, sizeof r) < 0) return -EFAULT;
    r.name[sizeof r.name - 1] = 0;
    if (req == SIOCSRTGW || req == SIOCSIFADDR || req == SIOCSIFNETMASK || req == SIOCDHCP)
        if (cur->uid != 0 || jailed()) return -EPERM;
    if (req == SIOCSRTGW) { gateway = r.v[0]; return 0; }
    if (req == SIOCGRTGW) r.v[0] = gateway;
    else if (req == SIOCGSOCKTAB) { if (socktab(r.v[0], r.v) < 0) return -ENOENT; }
    else {
        if (!(i = ifc_index(r.name))) return -ENODEV;
        if (req == SIOCDHCP) return dg_dhcp_bind(s, i);
        if (req == SIOCGIFADDR) r.v[0] = ifc[i].addr;
        else if (req == SIOCGIFNETMASK) r.v[0] = ifc[i].mask;
        else if (req == SIOCSIFADDR) {
            ifc[i].addr = r.v[0];
            if (!ifc[i].mask) ifc[i].mask = 4294967040;   /* /24 until told */
            return 0;
        } else if (req == SIOCSIFNETMASK) { ifc[i].mask = r.v[0]; return 0; }
        else return -ENOTTY;
    }
    return copyout(cur, va, (char *)&r, sizeof r) < 0 ? -EFAULT : 0;
}

static void in_tick(void)
{
    long now = clock_ms();
    ip4_expire(reass, now);
    pend_expire(now);
    tcp_tick();
}

/* the big tables live in frames, not in the module's image: insmod
 * then copies (and the linker writes) only code and small data */
static long tframes, dframes, ipframes, rframes;


static void tables_free(void)
{
    tcbs_release(0);
    if (tcbs) frames_release(tcbs, tframes);
    if (dgs) frames_release(dgs, dframes);
    if (ipmem) frames_release(ipmem, ipframes);
    if (reass) frames_release(reass, rframes);
    for (int i = 0; i < NPEND; i++) pend_clear(&pend[i]);
    ipmem = 0;
    reass = 0;
    tcbs = 0;
    dgs = 0;
    ntcb = 0;
}

long mod_init(void)
{
    tframes = frames_for(TCP_MAX_CONNS_CAP * sizeof(struct tcb *));
    dframes = frames_for(NDG * sizeof(struct dpcb));
    tcbs = (struct tcb **)frames_alloc((int)tframes);
    ntcb = 0;
    tcp_conns = 0;
    dgs = (struct dpcb *)frames_alloc((int)dframes);
    ipframes = frames_for(2 * IP4_MAX);
    rframes = frames_for(IP4_REASS * sizeof(struct ip4_frag));
    ipmem = (u8 *)frames_alloc((int)ipframes);
    reass = (struct ip4_frag *)frames_alloc((int)rframes);
    if (!tcbs || !dgs || !ipmem || !reass) { tables_free(); return -ENOMEM; }
    int lo = lo_index();
    if (lo && !ifc[lo].addr) { ifc[lo].addr = LOOPNET + 1; ifc[lo].mask = 4278190080; }
    ops.create = in_create;
    ops.bind = in_bind;
    ops.connect = in_connect;
    ops.listen = in_listen;
    ops.accept = in_accept;
    ops.dgbuf = ipmem + IP4_MAX;
    ops.dgmax = IP4_MAX;
    ops.send = in_send;
    ops.recv = in_recv;
    ops.poll = in_poll;
    ops.shutdown = in_shutdown;
    ops.close = in_close;
    ops.getname = in_getname;
    ops.ioctl = in_ioctl;
    ops.tick = in_tick;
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
