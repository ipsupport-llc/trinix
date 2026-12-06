/* inet4/ip.h - ARP, IPv4 and ICMP (included by inet4.c). */

typedef long ip4_time;

#define FRAG_COPY(d, s, n) kmemcpy(d, (void *)(s), n)
#define FRAG_ZERO(d, n) kmemset(d, 0, n)
#include "frag.h"
#undef FRAG_COPY
#undef FRAG_ZERO

static struct ip4_frag *reass;
static u8 *ipmem;                       /* outgoing datagram, then the socket staging buffer */

/* ---- ARP ---- */

#define NARP  16
#define NPEND 4
static struct arpent { long ip, time; int ifindex, state; u8 mac[6]; } arp[NARP];
static struct pend {
    long ip, len, time;
    int ifindex;
    u8 *big, data[1500];
} pend[NPEND];
static u8 bcastmac[6] = { 255, 255, 255, 255, 255, 255 };

static void arp_send(int ifindex, long op, u8 *tmac, long tip)
{
    u8 p[28];
    struct netdev *d = netdev_get(ifindex);
    if (!d) return;
    put16(p, 1);
    put16(p + 2, ETH_IP);
    p[4] = 6;
    p[5] = 4;
    put16(p + 6, op);
    kmemcpy(p + 8, d->mac, 6);
    put32(p + 14, ifc[ifindex].addr);
    if (tmac) kmemcpy(p + 18, tmac, 6); else kmemset(p + 18, 0, 6);
    put32(p + 24, tip);
    net_send_eth(ifindex, op == 1 ? bcastmac : tmac, ETH_ARP, p, 28);
}

static long ip_emit(int ifindex, u8 *mac, u8 *ip, long len);

static void pend_clear(struct pend *p)
{
    if (p->big) frames_release(p->big, frames_for(p->len));
    p->big = 0;
    p->len = 0;
}

static void pend_expire(long now)
{
    for (int i = 0; i < NPEND; i++)
        if (pend[i].len && now - pend[i].time >= IP4_REASS_MS) pend_clear(&pend[i]);
}

static struct arpent *arp_find(int ifindex, long ip)
{
    for (int i = 0; i < NARP; i++) if (arp[i].state && arp[i].ifindex == ifindex && arp[i].ip == ip) return &arp[i];
    return 0;
}

static void arp_learn(int ifindex, long ip, u8 *mac, int add)
{
    struct arpent *e = arp_find(ifindex, ip);
    if (!e && !add) return;
    if (!e) {
        e = &arp[0];                              /* a free one, else the oldest */
        for (int i = 0; i < NARP; i++) {
            if (!arp[i].state) { e = &arp[i]; break; }
            if (arp[i].time < e->time) e = &arp[i];
        }
    }
    e->ip = ip;
    e->ifindex = ifindex;
    e->state = 2;
    e->time = clock_ms();
    kmemcpy(e->mac, mac, 6);
    for (int i = 0; i < NPEND; i++)               /* what waited for it */
        if (pend[i].len && pend[i].ifindex == ifindex && pend[i].ip == ip) {
            struct pend *p = &pend[i];
            ip_emit(ifindex, mac, p->big ? p->big : p->data, p->len);
            pend_clear(p);
        }
}

static void arp_rx(int ifindex, u8 *f, long len)
{
    u8 *p = f + ETH_HLEN;
    if (len < ETH_HLEN + 28 || get16(p) != 1 || get16(p + 2) != ETH_IP) return;
    long op = get16(p + 6), sip = get32(p + 14), tip = get32(p + 24);
    int forus = ifc[ifindex].addr && tip == ifc[ifindex].addr;
    /* Finish a queued DHCPRELEASE even if its source was just removed. */
    int pending = 0;
    if (op == 2) {
        for (int i = 0; i < NPEND; i++)
            if (pend[i].len && pend[i].ifindex == ifindex && pend[i].ip == sip &&
                get32((pend[i].big ? pend[i].big : pend[i].data) + 12) == tip)
                pending = 1;
    }
    arp_learn(ifindex, sip, p + 8, forus || pending);
    if (op == 1 && forus) arp_send(ifindex, 2, p + 8, sip);
}

/* Queue the whole datagram during address resolution, then split it at
 * the link. Each next hop has one pending datagram. */
static long link_send(int ifindex, long hop, u8 *ip, long len)
{
    struct arpent *e;
    long now = clock_ms();
    if (is_lo(ifindex)) return ip_emit(ifindex, bcastmac, ip, len);   /* no ARP */
    if (hop == BCAST || (ifc[ifindex].mask != BCAST &&
                         hop == netpart(ifc[ifindex].addr, ifc[ifindex].mask) + (M32 - 1 - ifc[ifindex].mask)))
        return ip_emit(ifindex, bcastmac, ip, len);
    if ((e = arp_find(ifindex, hop)) && e->state == 2 && now - e->time < 600000)
        return ip_emit(ifindex, e->mac, ip, len);
    struct pend *p = &pend[0];                    /* hold it (the last one per hop) */
    for (int i = 0; i < NPEND; i++) {
        if (pend[i].len && pend[i].ifindex == ifindex && pend[i].ip == hop) { p = &pend[i]; break; }
        if (!pend[i].len || pend[i].time < p->time) p = &pend[i];
    }
    pend_clear(p);
    if (len > sizeof p->data) {
        p->big = (u8 *)frames_alloc((int)frames_for(len));
        if (!p->big) return -ENOBUFS;
    }
    p->ip = hop;
    p->ifindex = ifindex;
    p->time = now;
    p->len = len;
    kmemcpy(p->big ? p->big : p->data, ip, len);
    arp_send(ifindex, 1, 0, hop);
    return len;
}

/* ---- IP ---- */

static void ip_checksum(u8 *h, long hl)
{
    put16(h + 10, 0);
    put16(h + 10, net_csum_fold(net_csum(h, hl, 0)));
}

static long ip_mtu(int ifindex)
{
    struct netdev *d = netdev_get(ifindex);
    if (!d) return 0;
    return d->mtu < ETH_MAXFRAME - ETH_HLEN ? d->mtu : ETH_MAXFRAME - ETH_HLEN;
}

static long ip_emit(int ifindex, u8 *mac, u8 *ip, long len)
{
    long mtu = ip_mtu(ifindex);
    if (len <= mtu) return net_send_eth(ifindex, mac, ETH_IP, ip, len);
    if (mtu < 28 || get16(ip + 6) == 16384) return -EMSGSIZE;
    long step = (mtu - 20) / 8 * 8, payload = len - 20;
    kmemcpy(obuf, ip, 20);
    for (long off = 0; off < payload; off += step) {
        long n = payload - off;
        if (n + 20 > mtu) n = step;
        put16(obuf + 2, n + 20);
        put16(obuf + 6, off / 8 + (off + n < payload ? 8192 : 0));
        ip_checksum(obuf, 20);
        kmemcpy(obuf + 20, ip + 20 + off, n);
        long r = net_send_eth(ifindex, mac, ETH_IP, obuf, n + 20);
        if (r < 0) return r;
        if (off + n == payload) break;
    }
    return len;
}

static long ip_send_on(int i, long hop, u8 *h, long src, long dst, long proto, long len, int df)
{
    if (len > IP4_MAX - 20) return -EMSGSIZE;
    if (df && len + 20 > ip_mtu(i)) return -EMSGSIZE;
    h[0] = 69;                                   /* version 4, 5 words of header */
    h[1] = 0;
    put16(h + 2, len + 20);
    put16(h + 4, ipid);
    ipid = ipid % 65535 + 1;
    put16(h + 6, df ? 16384 : 0);
    h[8] = 64;
    h[9] = (u8)proto;
    put32(h + 12, src);
    put32(h + 16, dst);
    ip_checksum(h, 20);
    long r = link_send(i, hop, h, len + 20);
    return r < 0 ? r : len;
}

static long ip_send_data(u8 *h, long src, long dst, long proto, long len, int df)
{
    long hop;
    int i = route(dst, &hop);
    if (i < 0) return i;
    return ip_send_on(i, hop, h, src ? src : src_for(dst), dst, proto, len, df);
}

static long ip_send(long src, long dst, long proto, long len)
{
    return ip_send_data(obuf, src, dst, proto, len, 1);
}

static long pseudo(long src, long dst, long proto, long len)
{
    return src / 65536 + src % 65536 + dst / 65536 + dst % 65536 + proto + len;
}

static void icmp_input(long src, long dst, u8 *ip, u8 *p, long n);
static void udp_input(int ifindex, long src, long dst, u8 *p, long n, u8 *ip, int bootstrap);
static void tcp_input(long src, long dst, u8 *p, long n);
static void raw_input(long proto, u8 *ip, long n);

static void ip_input(int ifindex, u8 *p, long n, int bootstrap)
{
    if (n < 20 || p[0] / 16 != 4) return;
    long hl = p[0] % 16 * 4, tot = get16(p + 2);
    if (hl < 20 || tot < hl || tot > n || net_csum_fold(net_csum(p, hl, 0)) != 0) return;
    long f = get16(p + 6);
    if (f >= 32768) return;
    if (f % 16384) {
        if (bootstrap) return;
        p = ip4_reass(reass, clock_ms(), ifindex, p, (int)hl, (int)(tot - hl));
        if (!p) return;
        hl = p[0] % 16 * 4;
        tot = get16(p + 2);
        ip_checksum(p, hl);
    }
    long proto = p[9], src = get32(p + 12), dst = get32(p + 16);
    if (bootstrap) {
        if (proto == IPPROTO_UDP) udp_input(ifindex, src, dst, p + hl, tot - hl, p, 1);
        return;
    }
    raw_input(proto, p, tot);
    if (proto == IPPROTO_ICMP) icmp_input(src, dst, p, p + hl, tot - hl);
    else if (proto == IPPROTO_UDP) udp_input(ifindex, src, dst, p + hl, tot - hl, p, 0);
    else if (proto == IPPROTO_TCP) tcp_input(src, dst, p + hl, tot - hl);
}

static void ip_rx(int ifindex, u8 *f, long len)
{
    u8 *p = f + ETH_HLEN;
    long dst;
    if (len < ETH_HLEN + 20) return;
    dst = get32(p + 16);
    if (is_lo(ifindex)) {
        if (is_local(dst)) ip_input(ifindex, p, len - ETH_HLEN, 0);
        return;
    }
    struct ifc *c = &ifc[ifindex];
    if (!c->addr || !(dst == c->addr || dst == BCAST ||
                      dst == netpart(c->addr, c->mask) + (M32 - 1 - c->mask))) {
        if (p[9] == IPPROTO_UDP) ip_input(ifindex, p, len - ETH_HLEN, 1);
        return;
    }
    if (get32(p + 12) && arp_find(ifindex, get32(p + 12)))
        arp_learn(ifindex, get32(p + 12), f + 6, 0);
    ip_input(ifindex, p, len - ETH_HLEN, 0);
}

/* ---- ICMP ---- */

static void icmp_send(long src, long dst, long type, long code, u8 *data, long n)
{
    u8 *p = ipmem + 20;
    if (n > IP4_MAX - 24) return;
    p[0] = (u8)type;
    p[1] = (u8)code;
    put16(p + 2, 0);
    kmemcpy(p + 4, data, n);
    put16(p + 2, net_csum_fold(net_csum(p, n + 4, 0)));
    ip_send_data(ipmem, src, dst, IPPROTO_ICMP, n + 4, 0);
}

static void icmp_input(long src, long dst, u8 *ip, u8 *p, long n)
{
    if (n < 8 || net_csum_fold(net_csum(p, n, 0)) != 0) return;
    if (p[0] == 8 && is_local(dst)) icmp_send(dst, src, 0, 0, p + 4, n - 4);   /* echo */
}

/* "port unreachable", quoting the packet's header and 8 bytes */
static void icmp_unreach(u8 *ip, long code)
{
    u8 q[32];
    long hl = ip[0] % 16 * 4;
    kmemset(q, 0, 4);
    kmemcpy(q + 4, ip, hl + 8 > 28 ? 28 : hl + 8);
    icmp_send(get32(ip + 16), get32(ip + 12), 3, code, q, (hl + 8 > 28 ? 28 : hl + 8) + 4);
}

