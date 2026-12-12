/* inet4/udp.h - datagram sockets: UDP, and raw IP for ping (part of
 * inet4.c, included there).
 *
 * A datagram socket keeps up to NDQ received datagrams; more are
 * dropped, as UDP allows. A raw socket (root only) sends a payload of
 * its protocol (the kernel adds the IP header) and receives whole IP
 * packets, header included, as Linux's raw sockets do.
 */

#define NDG  16
#define NDQ  6
#define DGSMALL 1500
#define DG_LARGE_BUDGET (512 * 1024)

struct dgram { long len, addr, port; u8 *big, data[DGSMALL]; };
static struct dpcb {
    int used, raw, dhcp_if, dhcp_server;     /* DHCP on one interface: a client (68), a server (67) */
    long proto, laddr, lport, raddr, rport, ttl, tos;   /* IP_TTL, IP_TOS */
    struct socket *sock;
    struct dpcb *next;
    long generation;
    int qh, qn;
    struct dgram q[NDQ];
} *dgs;                                         /* NDG of them, in frames of their own (mod_init) */
static long dg_large_used;
static long next_udp = 49152, dg_generation;
#define DG_BUCKETS 32
static struct dg_bucket {
    long lock;
    struct dpcb *first;
} ports[DG_BUCKETS], protocols[DG_BUCKETS];

static void dg_link(struct dpcb *d, struct dg_bucket *b)
{
    net_take(&b->lock, NET_INDEX);
    d->next = b->first;
    b->first = d;
    net_drop(&b->lock);
}

static struct dpcb *dpcb(struct socket *s) { return (struct dpcb *)s->pcb; }

static int dg_create(struct socket *s, int raw)
{
    if (raw && (s->proto < 0 || s->proto > 255)) return -EPROTONOSUPPORT;
    for (int i = 0; i < NDG; i++)
        if (!dgs[i].used) {
            struct dpcb *d = &dgs[i];
            kmemset((char *)d, 0, sizeof(struct dpcb) - sizeof d->q);
            d->used = 1;
            d->raw = raw;
            d->proto = raw ? s->proto : IPPROTO_UDP;
            d->ttl = 64;
            d->tos = 0;
            d->sock = s;
            s->pcb = d;
            d->generation = ++dg_generation;
            if (raw) dg_link(d, &protocols[d->proto % DG_BUCKETS]);
            return 0;
        }
    return -ENOBUFS;
}

/* sendto can autobind without the BKL. Test and install under the
 * same port bucket. Only explicit binds (under the BKL, like setopt)
 * consult another socket's SO_REUSEADDR. */
static int dg_bind(struct socket *s, long addr, long port)
{
    struct dpcb *d = dpcb(s);
    if (d->lport) return -EINVAL;
    if (d->raw) {
        d->laddr = addr;
        d->lport = 1;
        return 0;
    }
    for (int k = 0; k < 16384; k++) {
        long p = port;
        if (!p) {
            do p = arch_cas(&next_udp, 0, 0);
            while (arch_cas(&next_udp, p, p == 65535 ? 49152 : p + 1) != p);
        }
        struct dg_bucket *b = &ports[p % DG_BUCKETS];
        net_take(&b->lock, NET_INDEX);
        struct dpcb *other;
        for (other = b->first; other; other = other->next)
            if (other->lport == p && !(port && s->reuseaddr && other->sock->reuseaddr)) break;
        if (!other) {
            d->laddr = addr;
            d->lport = p;
            d->next = b->first;
            b->first = d;
        }
        net_drop(&b->lock);
        if (!other) return 0;
        if (port) break;
    }
    return -EADDRINUSE;
}

/* a DHCP socket on interface i: a client's (port 68: it sends to 67
 * from the interface's address, 0 while it has none) or a server's
 * (port 67: it sends to 68, broadcast or to a client's address); each
 * receives only what comes in on its interface from the other port */
static int dg_dhcp_bind(struct socket *s, int i, int server)
{
    if (s->type != SOCK_DGRAM || is_lo(i)) return -EINVAL;
    struct dpcb *d = dpcb(s);
    long port = server ? 67 : 68;
    if (d->raw || d->lport || d->raddr) return -EINVAL;
    if (server && !ifc[i].addr) return -EADDRNOTAVAIL;
    for (int k = 0; k < NDG; k++)
        if (dgs[k].used && !dgs[k].raw && dgs[k].lport == port &&
            (!dgs[k].dhcp_if || dgs[k].dhcp_if == i)) return -EADDRINUSE;
    d->dhcp_if = i;
    d->dhcp_server = server;
    d->lport = port;
    dg_link(d, &ports[port % DG_BUCKETS]);
    return 0;
}

static int dg_connect(struct socket *s, long addr, long port)
{
    struct dpcb *d = dpcb(s);
    if (d->dhcp_if) return -EINVAL;
    if (!d->lport && dg_bind(s, 0, 0) < 0) return -EADDRINUSE;
    struct dg_bucket *b = d->raw ? &protocols[d->proto % DG_BUCKETS] : &ports[d->lport % DG_BUCKETS];
    net_take(&b->lock, NET_INDEX);
    d->raddr = addr;
    d->rport = port;
    d->generation = ++dg_generation;
    net_drop(&b->lock);
    return 0;
}

static long dg_send(struct socket *s, u8 *buf, long n, int to, long addr, long port)
{
    struct dpcb *d = dpcb(s);
    if (!to) {
        if (!d->raddr) return -EDESTADDRREQ;
        addr = d->raddr;
        port = d->rport;
    }
    if (!d->lport && dg_bind(s, 0, 0) < 0) return -EADDRINUSE;
    long src = d->laddr && d->laddr != BCAST ? d->laddr : src_for(addr);
    if (d->dhcp_if) {
        if (port != (d->dhcp_server ? 68 : 67)) return -EINVAL;
        src = ifc[d->dhcp_if].addr;
    }
    if (d->raw) {
        if (n > IP4_MAX - 20) return -EMSGSIZE;
        kmemcpy(ipmem + 20, buf, n);
        return ip_send_data(ipmem, src, addr, d->proto, n, 0, d->ttl + d->tos * 256);
    }
    if (n > IP4_MAX - 28) return -EMSGSIZE;
    if (!port) return -EINVAL;
    u8 *p = ipmem + 20;
    put16(p, d->lport);
    put16(p + 2, port);
    put16(p + 4, n + 8);
    put16(p + 6, 0);
    kmemcpy(p + 8, buf, n);
    long c = net_csum_fold(net_csum(p, n + 8, pseudo(src, addr, IPPROTO_UDP, n + 8)));
    put16(p + 6, c ? c : 65535);
    long r;
    if (d->dhcp_if) {
        int i = d->dhcp_if;
        long hop = addr;
        if (addr != BCAST && netpart(addr, ifc[i].mask) != netpart(src, ifc[i].mask)) {
            hop = rt_default_gw();
            if (!hop || netpart(hop, ifc[i].mask) != netpart(src, ifc[i].mask)) return -ENETUNREACH;
        }
        r = ip_send_on(i, hop, ipmem, src, addr, IPPROTO_UDP, n + 8, 0, d->ttl + d->tos * 256);
    } else r = ip_send_data(ipmem, src, addr, IPPROTO_UDP, n + 8, 0, d->ttl + d->tos * 256);
    return r < 0 ? r : n;
}

static void dg_queue(struct dpcb *d, u8 *data, long n, long addr, long port)
{
    if (d->qn == NDQ || n > IP4_MAX) return;
    struct dgram *g = &d->q[(d->qh + d->qn) % NDQ];
    if (n > DGSMALL) {
        long frames = frames_for(n);
        if (net_add(&dg_large_used, frames * PAGE) > DG_LARGE_BUDGET) {
            net_add(&dg_large_used, -frames * PAGE);
            return;
        }
        g->big = (u8 *)frames_alloc((int)frames);
        if (!g->big) { net_add(&dg_large_used, -frames * PAGE); return; }
    }
    d->qn++;
    g->len = n;
    g->addr = addr;
    g->port = port;
    kmemcpy(g->big ? g->big : g->data, data, n);
    sock_wakeup(d->sock);
}

static void dg_pop(struct dpcb *d)
{
    struct dgram *g = &d->q[d->qh];
    if (g->big) {
        long frames = frames_for(g->len);
        frames_release(g->big, frames);
        net_add(&dg_large_used, -frames * PAGE);
        g->big = 0;
    }
    d->qh = (d->qh + 1) % NDQ;
    d->qn--;
}

static long dg_recv(struct socket *s, u8 *buf, long n, char *a, long *alen, long flags)
{
    struct dpcb *d = dpcb(s);
    if (!d->qn) return -EAGAIN;
    struct dgram *g = &d->q[d->qh];
    long whole = g->len;
    if (n > g->len) n = g->len;                    /* the rest of it is lost */
    kmemcpy(buf, g->big ? g->big : g->data, n);
    sin_put(a, alen, g->addr, g->port);
    if (!(flags & 2)) dg_pop(d);   /* MSG_PEEK keeps it */
    return flags & 32 ? whole : n; /* MSG_TRUNC: the datagram's whole length */
}

static long dg_poll(struct socket *s) { return (dpcb(s)->qn ? POLLIN : 0) | POLLOUT; }

static void dg_close(struct socket *s)
{
    struct dpcb *d = dpcb(s);
    if (d) {
        struct dg_bucket *b = d->raw ? &protocols[d->proto % DG_BUCKETS] : &ports[d->lport % DG_BUCKETS];
        net_take(&b->lock, NET_INDEX);
        struct dpcb **p = &b->first;
        while (*p && *p != d) p = &(*p)->next;
        if (*p) *p = d->next;
        net_drop(&b->lock);
        while (d->qn) dg_pop(d);
        d->used = 0;
    }
    s->pcb = 0;
}

static int dg_getname(struct socket *s, char *a, long *alen, int peer)
{
    struct dpcb *d = dpcb(s);
    if (peer && !d->raddr) return -ENOTCONN;
    if (peer) sin_put(a, alen, d->raddr, d->rport);
    else sin_put(a, alen, d->laddr, d->raw ? 0 : d->lport);
    return 0;
}

/* A ktab address survives close. Check the index again under its
 * socket lock before following any pointer into the socket. */
static struct dpcb *dg_validate(struct dg_bucket *b, struct socket *s, long gen)
{
    net_take(&b->lock, NET_INDEX);
    struct dpcb *d = b->first;
    while (d && (d->sock != s || d->generation != gen)) d = d->next;
    net_drop(&b->lock);
    return d;
}

static void udp_input(int ifindex, long src, long dst, u8 *p, long n, u8 *ip, int bootstrap)
{
    if (n < 8) return;
    long len = get16(p + 4), sport = get16(p), dport = get16(p + 2);
    if (len < 8 || len > n || (bootstrap && (sport != 67 || dport != 68))) return;
    if (get16(p + 6) && net_csum_fold(net_csum(p, len, pseudo(src, dst, IPPROTO_UDP, len))) != 0) return;
    struct dpcb *best = 0;
    struct dg_bucket *b = &ports[dport % DG_BUCKETS];
    net_take(&b->lock, NET_INDEX);
    for (struct dpcb *d = b->first; d; d = d->next) {
        if (!d->used || d->raw || d->lport != dport) continue;
        if (d->dhcp_if) {
            if (d->dhcp_if == ifindex && sport == (d->dhcp_server ? 68 : 67) && (!bootstrap || !d->dhcp_server)) best = d;
            continue;
        }
        if (bootstrap) continue;
        if (d->laddr && d->laddr != dst && dst != BCAST) continue;
        if (d->raddr && (d->raddr != src || d->rport != sport)) continue;
        if (!best || d->raddr) best = d;           /* a connected socket wins */
    }
    struct socket *s = best ? best->sock : 0;
    long gen = best ? best->generation : 0;
    net_drop(&b->lock);
    if (s) {
        sock_lock(s);
        if (dg_validate(b, s, gen)) dg_queue(best, p + 8, len - 8, src, sport);
        sock_unlock(s);
    }
    else if (!bootstrap && dst != BCAST) icmp_unreach(ifindex, ip, 3);
}

static void raw_input(long proto, u8 *ip, long n)
{
    struct dg_bucket *b = &protocols[proto % DG_BUCKETS];
    struct socket *targets[NDG];
    long gen[NDG];
    int count = 0;
    net_take(&b->lock, NET_INDEX);
    for (struct dpcb *d = b->first; d; d = d->next)
        if (d->proto == proto) {
            targets[count] = d->sock;
            gen[count++] = d->generation;
        }
    net_drop(&b->lock);
    for (int i = 0; i < count; i++) {
        struct socket *s = targets[i];
        sock_lock(s);
        if (dg_validate(b, s, gen[i]))
            dg_queue(dpcb(s), ip, n, get32(ip + 12), 0);
        sock_unlock(s);
    }
}
