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
static u8 *tx_lobuf;                            /* a packet built in lo's queue (tcp_seg), room before it */
static u8 *tx_devbuf;                           /* one built in a device's DMA buffer (tcp_seg), room before it */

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
    return d->mtu < NET_MAXFRAME - ETH_HLEN ? d->mtu : NET_MAXFRAME - ETH_HLEN;
}

struct ip_frag_out { int ifindex; u8 *mac; };

static long ip_frag_emit(void *ctx, const unsigned char *p, long n)
{
    struct ip_frag_out *o = (struct ip_frag_out *)ctx;
    return net_send_eth(o->ifindex, o->mac, ETH_IP, (u8 *)p, n);
}

static long ip_emit(int ifindex, u8 *mac, u8 *ip, long len)
{
    long mtu = ip_mtu(ifindex);
    if (len <= mtu) return ip == obuf || ip == tx_lobuf || ip == tx_devbuf ? net_send_eth_room(ifindex, mac, ETH_IP, ip, len)
                                      : net_send_eth(ifindex, mac, ETH_IP, ip, len);
    long hl = ip[0] % 16 * 4, bits = get16(ip + 6);
    if (mtu < hl + 8 || bits / 16384 % 2) return -EMSGSIZE;
    struct ip_frag_out out = { ifindex, mac };
    long r = ip4_fragment(ip, len, mtu, obuf, ip_frag_emit, &out);
    return r == -1 ? -EMSGSIZE : r;
}

static long pseudo(long src, long dst, long proto, long len);

/* the device fills in TCP/UDP checksums itself (the VisionFive 2's
 * GMAC, every frame: it ignores what the field holds) */
static int tx_offload(int i)
{
    struct netdev *d = netdev_get(i);
    return d && (d->offload & NETDEV_TXCSUM);
}
static long tx_csum_at = -1;                    /* ip_send_csum's */
static int rx_lo;                               /* tcp_input need not sum it: lo, or the device checked it */

/* ttl: the TTL in bits 0-7 and the TOS in bits 8-15 (a socket's IP_TTL
 * and IP_TOS; 0 there for the stack's own packets) */
static long ip_send_on(int i, long hop, u8 *h, long src, long dst, long proto, long len, int df, long ttl)
{
    if (len > IP4_MAX - 20) return -EMSGSIZE;
    if (df && len + 20 > ip_mtu(i)) return -EMSGSIZE;
    h[0] = 69;                                   /* version 4, 5 words of header */
    h[1] = (u8)(ttl / 256 % 256);                /* TOS */
    put16(h + 2, len + 20);
    put16(h + 4, ipid);
    ipid = ipid % 65535 + 1;
    put16(h + 6, df ? 16384 : 0);
    h[8] = (u8)(ttl % 256);
    h[9] = (u8)proto;
    put32(h + 12, src);
    put32(h + 16, dst);
    ip_checksum(h, 20);
    if (tx_csum_at >= 0 && !is_lo(i) && !tx_offload(i))   /* the L4 checksum, but over lo or a device that fills it in */
        put16(h + 20 + tx_csum_at, net_csum_fold(net_csum(h + 20, len, pseudo(src, dst, proto, len))));
    if (pf_test(PF_OUT, i, h, len + 20) == PF_BLOCK) return -EPERM;   /* the packet filter */
    long r = link_send(i, hop, h, len + 20);
    return r < 0 ? r : len;
}

static long ip_send_data(u8 *h, long src, long dst, long proto, long len, int df, long ttl)
{
    long hop;
    int i = route(dst, &hop);
    if (i < 0) return i;
    return ip_send_on(i, hop, h, src ? src : src_for(dst), dst, proto, len, df, ttl);
}

static long ip_send_ttl(long src, long dst, long proto, long len, long ttl)
{
    return ip_send_data(obuf, src, dst, proto, len, 1, ttl);
}

/* Send obuf's payload with its L4 checksum (0 in it now, at offset at)
 * filled once the interface is known: not over lo, as Linux does not
 * either, and what lo delivers is not checked (rx_lo); not for a device
 * that fills it in (tx_offload). A frame that never leaves memory needs
 * no sum, and the two passes over every byte were most of a loopback
 * transfer's cost. tcpdump shows such a segment's checksum as 0. */
static long ip_send_csum(u8 *h, long src, long dst, long proto, long len, long ttl, long at)
{
    tx_csum_at = at;
    long r = ip_send_data(h, src, dst, proto, len, 1, ttl);
    tx_csum_at = -1;
    return r;
}

static long ip_send(long src, long dst, long proto, long len)
{
    return ip_send_ttl(src, dst, proto, len, 64);
}

static long pseudo(long src, long dst, long proto, long len)
{
    return src / 65536 + src % 65536 + dst / 65536 + dst % 65536 + proto + len;
}

static void icmp_input(long src, long dst, u8 *ip, u8 *p, long n);
static void icmp_error(int ifindex, u8 *ip, long type, long code, long mtu);
static void udp_input(int ifindex, long src, long dst, u8 *p, long n, u8 *ip, int bootstrap);
static void tcp_input(long src, long dst, u8 *p, long n);
static void raw_input(long proto, u8 *ip, long n);

static long ipstat_forwarded, ipstat_noroute, ipstat_ttl;

static int ip_header_valid(u8 *p, long n, long *hlp, long *totp)
{
    if (n < 20 || p[0] / 16 != 4) return 0;
    long hl = p[0] % 16 * 4, tot = get16(p + 2);
    if (hl < 20 || hl > 60 || tot < hl || tot > n || net_csum_fold(net_csum(p, hl, 0)) != 0) return 0;
    *hlp = hl;
    *totp = tot;
    return 1;
}

/* RFC 1812's exceptions: no errors about ICMP errors or non-first
 * fragments. Broadcast packets never reach forwarding. */
static int icmp_error_ok(u8 *p, long hl, long tot)
{
    long bits = get16(p + 6);
    if (bits % 8192) return 0;
    if (p[9] == IPPROTO_ICMP && tot > hl) {
        long t = p[hl];
        if (t == 3 || t == 4 || t == 5 || t == 11 || t == 12) return 0;
    }
    return 1;
}

static int bad_forward_source(long src)
{
    return !src || is_loopnet(src) || is_mcast(src) || is_bcast(src);
}

/* forward one datagram already checked to be neither ours nor broadcast */
static void ip_forward(int ifindex, u8 *p, long n)
{
    long hl, tot;
    if (!ip_header_valid(p, n, &hl, &tot)) return;
    long f = get16(p + 6);
    if (f >= 32768) return;
    long src = get32(p + 12), dst = get32(p + 16);
    if (!dst || is_loopnet(dst) || bad_forward_source(src)) return;
    if (p[8] <= 1) {
        ipstat_ttl++;
        if (icmp_error_ok(p, hl, tot)) icmp_error(ifindex, p, 11, 0, 0);
        return;
    }
    long hop;
    int out = route(dst, &hop);
    if (out < 0) {
        ipstat_noroute++;
        if (icmp_error_ok(p, hl, tot)) icmp_error(ifindex, p, 3, 0, 0);
        return;
    }
    long mtu = ip_mtu(out);
    if (tot > mtu && (f / 16384 % 2 || mtu < hl + 8)) {
        if (icmp_error_ok(p, hl, tot)) icmp_error(ifindex, p, 3, 4, mtu);
        return;
    }
    net_rx_wrote = 1;                                                  /* the TTL, the sum, NAT: in place */
    p[8]--;
    ip_checksum(p, hl);
    if (pf_test(PF_OUT, out, p, tot) == PF_BLOCK) return;              /* filtered, or NAT's source */
    if (link_send(out, hop, p, tot) >= 0) ipstat_forwarded++;
}

static void ip_input(int ifindex, u8 *p, long n, int bootstrap)
{
    long hl, tot;
    if (!ip_header_valid(p, n, &hl, &tot)) return;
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
    else if (proto == IPPROTO_TCP) {
        rx_lo = is_lo(ifindex) || net_rx_csum;   /* lo, or the device checked it: no sum again */
        tcp_input(src, dst, p + hl, tot - hl);
        rx_lo = 0;
    }
}

/* a unicast DHCP server offer can be for the address being acquired,
 * not yet one of ours; everything else not for us is forwarding's */
static int dhcp_offer(u8 *p, long n)
{
    if (n < 20 || p[0] / 16 != 4) return 0;
    long hl = p[0] % 16 * 4;
    if (hl < 20 || n < hl + 8 || p[9] != IPPROTO_UDP || get16(p + 6) % 8192) return 0;
    return get16(p + hl) == 67 && get16(p + hl + 2) == 68;
}

static void ip_rx(int ifindex, u8 *f, long len)
{
    u8 *p = f + ETH_HLEN;
    long dst, n = len - ETH_HLEN, hl, tot;
    if (len < ETH_HLEN + 20) return;
    dst = get32(p + 16);
    if (is_lo(ifindex)) {
        if (is_local(dst)) ip_input(ifindex, p, n, 0);
        return;
    }
    if (is_loopnet(dst)) return;
    if (pf_on()) {
        net_rx_wrote = 1;                        /* pf may rewrite it (NAT, rdr): in place */
        /* the filter sees whole datagrams (as pf's scrub): a fragment
         * waits here for the rest, then all of it goes on as one */
        if (!ip_header_valid(p, n, &hl, &tot)) return;
        if (get16(p + 6) % 16384 && !dhcp_offer(p, n)) {
            p = ip4_reass(reass, clock_ms(), ifindex, p, (int)hl, (int)(tot - hl));
            if (!p) return;
            ip_checksum(p, p[0] % 16 * 4);
            n = get16(p + 2);
        }
        if (pf_test(PF_IN, ifindex, p, n) == PF_BLOCK) return;
        dst = get32(p + 16);             /* a redirect, or NAT's way back, may change it */
    }
    if (!is_local(dst) && !is_bcast(dst)) {
        if (dhcp_offer(p, n)) ip_input(ifindex, p, n, 1);
        else if (!is_mcast(dst) && ip_forwarding) ip_forward(ifindex, p, n);
        return;
    }
    if (get32(p + 12) && arp_find(ifindex, get32(p + 12)))
        arp_learn(ifindex, get32(p + 12), f + 6, 0);
    ip_input(ifindex, p, n, 0);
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
    ip_send_data(ipmem, src, dst, IPPROTO_ICMP, n + 4, 0, 64);
}

static void icmp_input(long src, long dst, u8 *ip, u8 *p, long n)
{
    if (n < 8 || net_csum_fold(net_csum(p, n, 0)) != 0) return;
    if (p[0] == 8 && is_local(dst)) icmp_send(dst, src, 0, 0, p + 4, n - 4);   /* echo */
}

/* an ICMP error, quoting the packet's header and 8 bytes of payload */
static void icmp_error(int ifindex, u8 *ip, long type, long code, long mtu)
{
    u8 q[32];
    long hl = ip[0] % 16 * 4, tot = get16(ip + 2);
    long qn = tot < hl + 8 ? tot : hl + 8;
    if (qn > 28) qn = 28;
    kmemset(q, 0, 4);
    if (type == 3 && code == 4) put16(q + 2, mtu);
    kmemcpy(q + 4, ip, qn);
    long dst = get32(ip + 16), src = is_local(dst) ? dst : ifc[ifindex].addr;
    icmp_send(src, get32(ip + 12), type, code, q, qn + 4);
}

/* "port unreachable" to the sender of a UDP datagram */
static void icmp_unreach(int ifindex, u8 *ip, long code)
{
    icmp_error(ifindex, ip, 3, code, 0);
}

