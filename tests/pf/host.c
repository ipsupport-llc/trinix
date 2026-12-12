/* Host test of inet4's packet filter and NAT (os/modules/inet4/pf.h):
 * a router R with a LAN on eth0 (10.0.0.1/24, host A 10.0.0.2, server S
 * 10.0.0.5) and an uplink on eth1 (192.168.7.1/24, host W 192.168.7.2).
 * Packets go in through ip_rx; what R sends comes out of net_send_eth
 * (tests/lib/inet4host.h). Every translated packet's IP, TCP, UDP and
 * ICMP checksums are checked from scratch. */
#include "../lib/inet4host.h"

static long ipnum(int a, int b, int c, int d) { return ((a * 256L + b) * 256 + c) * 256 + d; }

static long A, S, R0, R1, W;
static int fails, checks;

static void check(int x, const char *what)
{
    checks++;
    if (!x) { printf("FAIL pf host: %s\n", what); fails++; }
}

/* ---- packets ---- */

static u8 frame[1700];

static u8 *ip_hdr(long src, long dst, long proto, long l4len, long ttl)
{
    u8 *p = frame + ETH_HLEN;
    memset(frame, 0, sizeof frame);
    p[0] = 0x45;
    put16(p + 2, 20 + l4len);
    put16(p + 4, 4321);
    p[8] = (u8)ttl;
    p[9] = (u8)proto;
    put32(p + 12, src);
    put32(p + 16, dst);
    ip_checksum(p, 20);
    return p;
}

static void l4_sum(u8 *p)
{
    long len = get16(p + 2) - 20, proto = p[9];
    u8 *l = p + 20;
    long at = proto == 6 ? 16 : proto == 17 ? 6 : 2;
    put16(l + at, 0);
    long c = proto == 1 ? net_csum_fold(net_csum(l, len, 0))
                        : net_csum_fold(net_csum(l, len, pseudo(get32(p + 12), get32(p + 16), proto, len)));
    if (proto == 17 && c == 0) c = 65535;
    put16(l + at, c);
}

static u8 *tcp_pkt(long src, long sp, long dst, long dp, int flags)
{
    u8 *p = ip_hdr(src, dst, 6, 24, 64), *l = p + 20;
    put16(l, sp);
    put16(l + 2, dp);
    put32(l + 4, 1000);
    put32(l + 8, flags & 16 ? 2000 : 0);
    l[12] = 5 * 16;
    l[13] = (u8)flags;
    put16(l + 14, 8192);
    l[20] = 'h'; l[21] = 'i'; l[22] = '!'; l[23] = '\n';
    l4_sum(p);
    return p;
}

static u8 *udp_pkt(long src, long sp, long dst, long dp, int nosum)
{
    u8 *p = ip_hdr(src, dst, 17, 12, 64), *l = p + 20;
    put16(l, sp);
    put16(l + 2, dp);
    put16(l + 4, 12);
    l[8] = 'q'; l[9] = 'u'; l[10] = 'e'; l[11] = 'r';
    if (!nosum) l4_sum(p);
    return p;
}

static u8 *echo_pkt(long src, long dst, int type, long id)
{
    u8 *p = ip_hdr(src, dst, 1, 16, 64), *l = p + 20;
    l[0] = (u8)type;
    put16(l + 4, id);
    put16(l + 6, 1);
    memcpy(l + 8, "pingpong", 8);
    l4_sum(p);
    return p;
}

static void rx(int ifindex)
{
    nout = 0;
    ip_rx(ifindex, frame, ETH_HLEN + get16(frame + ETH_HLEN + 2));
}

static int sums_ok(u8 *p)
{
    long len = get16(p + 2) - 20, proto = p[9];
    if (net_csum_fold(net_csum(p, 20, 0))) return 0;
    if (proto == 1) return net_csum_fold(net_csum(p + 20, len, 0)) == 0;
    if (proto == 17 && get16(p + 26) == 0) return 1;
    return net_csum_fold(net_csum(p + 20, len, pseudo(get32(p + 12), get32(p + 16), proto, len))) == 0;
}

static int sent(int ifindex, long src, long sp, long dst, long dp)
{
    if (nout != 1 || outif[0] != ifindex) return 0;
    u8 *p = outdata[0];
    long s = get32(p + 12), d = get32(p + 16), a = 0, b = 0;
    if (p[9] == 6 || p[9] == 17) { a = get16(p + 20); b = get16(p + 22); }
    else if (p[9] == 1) a = b = get16(p + 24);
    return s == src && d == dst && (sp < 0 || a == sp) && (dp < 0 || b == dp) && sums_ok(p);
}

/* ---- rules ---- */

static int list_n;
static struct pf_ioc_rule rl[32];

static struct pf_ioc_rule *rule(int list, int action)
{
    struct pf_ioc_rule *r = &rl[list_n++];
    memset(r, 0, sizeof *r);
    r->list = list;
    r->action = action;
    r->icmp_type = -1;
    r->sport_lo = r->dport_lo = 1;
    r->keep = action == PF_PASS;
    return r;
}

static void net(struct pf_ioc_addr *a, long addr, int len)
{
    a->type = PF_ADDR_MASK;
    a->addr = addr;
    a->mask = len ? 4294967296L - (1L << (32 - len)) : 0;
}

static void ifaddr(struct pf_ioc_addr *a, const char *name)
{
    a->type = PF_ADDR_IF;
    strcpy(a->ifname, name);
}

static long load(int block_return)
{
    struct pf_ioc_opt o;
    memset(&o, 0, sizeof o);
    o.block_return = block_return;
    long e = pf_ioctl(SIOCPFBEGIN, 0);
    for (int i = 0; i < list_n && !e; i++) e = pf_ioctl(SIOCPFADD, (long)&rl[i]);
    if (!e) e = pf_ioctl(SIOCPFSETOPT, (long)&o);
    if (!e) e = pf_ioctl(SIOCPFCOMMIT, 0);
    list_n = 0;
    return e;
}

static long states(void)
{
    struct pf_ioc_status st;
    pf_ioctl(SIOCPFSTATUS, (long)&st);
    return st.states;
}

/* the router's standard ruleset: NAT out eth1, nothing in from it */
static void router_rules(int with_rdr)
{
    struct pf_ioc_rule *r = rule(PF_LIST_NAT, PF_NAT);
    strcpy(r->ifname, "eth1");
    net(&r->src, ipnum(10, 0, 0, 0), 24);
    ifaddr(&r->to, "eth1");
    if (with_rdr) {
        r = rule(PF_LIST_RDR, PF_RDR);
        strcpy(r->ifname, "eth1");
        r->proto = 6;
        ifaddr(&r->dst, "eth1");
        r->dport_lo = r->dport_hi = 8080;
        net(&r->to, S, 32);
        r->to_port_lo = 80;
    }
    r = rule(PF_LIST_FILTER, PF_BLOCK);
    r->dir = PF_IN;
    strcpy(r->ifname, "eth1");
    r = rule(PF_LIST_FILTER, PF_PASS);
    r->dir = PF_OUT;
    r = rule(PF_LIST_FILTER, PF_PASS);
    r->dir = PF_IN;
    strcpy(r->ifname, "eth0");
    if (with_rdr) {                       /* to the server, as translated */
        r = rule(PF_LIST_FILTER, PF_PASS);
        r->dir = PF_IN;
        strcpy(r->ifname, "eth1");
        r->proto = 6;
        net(&r->dst, S, 32);
        r->dport_lo = r->dport_hi = 80;
    }
}

int main(void)
{
    u8 mac[6] = { 2, 3, 4, 5, 6, 7 };
    A = ipnum(10, 0, 0, 2); S = ipnum(10, 0, 0, 5); R0 = ipnum(10, 0, 0, 1);
    R1 = ipnum(192, 168, 7, 1); W = ipnum(192, 168, 7, 2);
    if (mod_init() != 0) return 1;
    ifc[1].addr = R0; ifc[1].mask = 4294967040L;
    ifc[2].addr = R1; ifc[2].mask = 4294967040L;
    arp_learn(1, A, mac, 1);
    arp_learn(1, S, mac, 1);
    arp_learn(2, W, mac, 1);
    ip_forwarding = 1;

    /* off: forwarded as it is */
    tcp_pkt(A, 40000, W, 80, 2);
    rx(1);
    check(sent(2, A, 40000, W, 80), "with pf off a packet is forwarded unchanged");

    router_rules(1);
    check(load(0) == 0, "the router's rules load");
    check(pf_ioctl(SIOCPFSTART, 0) == 0, "pf starts");

    /* TCP out through NAT and its answer back */
    tcp_pkt(A, 40000, W, 80, 2);
    rx(1);
    check(sent(2, R1, -1, W, 80), "TCP SYN leaves with the uplink's address, sums right");
    long np = nout ? get16(outdata[0] + 20) : 0;
    check(np >= 50001 && np <= 65535, "NAT's port is from 50001-65535");
    check(states() == 2, "two states for the forwarded connection: in on eth0, out on eth1");
    tcp_pkt(W, 80, R1, np, 18);
    rx(2);
    check(sent(1, W, 80, A, 40000), "SYN+ACK comes back to A's port, sums right");
    tcp_pkt(A, 40000, W, 80, 16);
    rx(1);
    check(sent(2, R1, np, W, 80), "A's ACK keeps the same translation");
    tcp_pkt(W, 81, R1, np, 18);
    rx(2);
    check(nout == 0, "another port of W does not match the state, and in on eth1 is blocked");

    /* a second LAN host to the same place: another port */
    tcp_pkt(S, 40000, W, 80, 2);
    rx(1);
    check(sent(2, R1, -1, W, 80) && get16(outdata[0] + 20) != np, "a second host gets a port of its own");

    /* UDP, with and without a checksum */
    udp_pkt(A, 5353, W, 53, 0);
    rx(1);
    long up = nout ? get16(outdata[0] + 20) : 0;
    check(sent(2, R1, -1, W, 53), "UDP leaves translated, checksum right");
    udp_pkt(W, 53, R1, up, 0);
    rx(2);
    check(sent(1, W, 53, A, 5353), "the UDP answer comes back");
    udp_pkt(A, 5354, W, 53, 1);
    rx(1);
    check(nout == 1 && get16(outdata[0] + 26) == 0, "a UDP datagram without a checksum stays without one");

    /* ICMP echo: the identifier is translated */
    echo_pkt(A, W, 8, 77);
    rx(1);
    long id = nout ? get16(outdata[0] + 24) : 0;
    check(sent(2, R1, -1, W, -1), "echo request leaves translated, ICMP checksum right");
    echo_pkt(W, R1, 0, id);
    rx(2);
    check(sent(1, W, 77, A, 77), "echo reply comes back to A with its own identifier");

    /* an ICMP error about the translated UDP datagram comes back to A */
    {
        u8 quote[28];
        udp_pkt(R1, up, W, 53, 0);
        memcpy(quote, frame + ETH_HLEN, 28);
        u8 *p = ip_hdr(W, R1, 1, 36, 64), *l = p + 20;
        l[0] = 3;
        l[1] = 3;
        memcpy(l + 8, quote, 28);
        l4_sum(p);
        rx(2);
        check(sent(1, W, -1, A, -1), "port unreachable reaches A, sums right");
        u8 *q = outdata[0] + 28;
        check(nout == 1 && get32(q + 12) == A && get16(q + 20) == 5353 && net_csum_fold(net_csum(q, 20, 0)) == 0,
              "the quoted header is A's own again");
    }

    /* rdr: W reaches the server through the uplink's port 8080 */
    tcp_pkt(W, 33000, R1, 8080, 2);
    rx(2);
    check(sent(1, W, 33000, S, 80), "rdr sends 8080 on the uplink to the server's 80");
    tcp_pkt(S, 80, W, 33000, 18);
    rx(1);
    check(sent(2, R1, 8080, W, 33000), "the server's answer leaves from the uplink's 8080");

    /* blocked: unsolicited in on eth1, silently, then with return */
    udp_pkt(W, 1000, R1, 9999, 0);
    rx(2);
    check(nout == 0, "an unsolicited datagram from the uplink is dropped");
    router_rules(1);
    load(1);
    tcp_pkt(W, 2000, R1, 22, 2);
    rx(2);
    check(nout == 1 && outif[0] == 2 && outdata[0][9] == 6 && (outdata[0][33] & 4) && get32(outdata[0] + 16) == W,
          "block-policy return answers a SYN with a RST");
    udp_pkt(W, 1000, R1, 9999, 0);
    rx(2);
    check(nout == 1 && outdata[0][9] == 1 && outdata[0][20] == 3 && outdata[0][21] == 3,
          "and a datagram with port unreachable");
    check(states() >= 5, "states outlive a reload");

    /* quick and last match */
    {
        struct pf_ioc_rule *r = rule(PF_LIST_FILTER, PF_BLOCK);
        r->dir = PF_IN;
        r->quick = 1;
        r->proto = 17;
        r->dport_lo = r->dport_hi = 9;
        rule(PF_LIST_FILTER, PF_PASS);
        load(0);
        udp_pkt(A, 1111, W, 9, 0);
        rx(1);
        check(nout == 0, "a quick block wins over a later pass");
        udp_pkt(A, 1111, W, 10, 0);
        rx(1);
        check(nout == 1, "the last match passes what the quick rule leaves");
        r = rule(PF_LIST_FILTER, PF_PASS);
        r = rule(PF_LIST_FILTER, PF_BLOCK);
        r->proto = 17;
        r->dport_lo = 7000; r->dport_hi = 7010;
        load(0);
        udp_pkt(A, 1111, W, 7005, 0);
        rx(1);
        check(nout == 0, "the last matching rule (a port range) blocks");
        udp_pkt(A, 1111, W, 7011, 0);
        rx(1);
        check(nout == 1, "outside the range it passes");
    }

    /* our own packets: a block out refuses the send */
    {
        struct pf_ioc_rule *r = rule(PF_LIST_FILTER, PF_BLOCK);
        r->dir = PF_OUT;
        r->proto = 17;
        net(&r->dst, W, 32);
        load(0);
        long e = ip_send_data(obuf, 0, W, 17, 8, 0, 64);
        check(e == -EPERM, "a blocked packet of our own fails with EPERM");
    }

    /* states go when they expire */
    pf_ioctl(SIOCPFCLRSTATES, 0);
    check(states() == 0, "-F states empties the table");
    router_rules(0);
    load(0);
    udp_pkt(A, 6000, W, 53, 0);
    rx(1);
    check(states() == 2, "states for the datagram");
    now_ms += 31000;
    in_tick();
    check(states() == 0, "unanswered UDP states go after 30 s");

    /* fragments are reassembled before the filter, and translated whole */
    {
        u8 big[1200];
        u8 *p = udp_pkt(A, 7000, W, 53, 0);
        long len = 1000;
        memcpy(big, p, 20);
        put16(big + 2, 20 + len);
        put16(big + 20, 7000); put16(big + 22, 53); put16(big + 24, len); put16(big + 26, 0);
        for (long i = 28; i < 20 + len; i++) big[i] = (u8)(i * 7);
        memcpy(frame + ETH_HLEN, big, 20 + len);
        l4_sum(frame + ETH_HLEN);
        memcpy(big, frame + ETH_HLEN, 20 + len);
        /* first fragment: 512 bytes of payload, then the rest */
        memcpy(frame + ETH_HLEN, big, 20 + 512);
        put16(frame + ETH_HLEN + 2, 532);
        put16(frame + ETH_HLEN + 6, 8192);
        ip_checksum(frame + ETH_HLEN, 20);
        rx(1);
        check(nout == 0, "the first fragment waits for the rest");
        memcpy(frame + ETH_HLEN, big, 20);
        memcpy(frame + ETH_HLEN + 20, big + 20 + 512, len - 512);
        put16(frame + ETH_HLEN + 2, 20 + len - 512);
        put16(frame + ETH_HLEN + 6, 512 / 8);
        ip_checksum(frame + ETH_HLEN, 20);
        rx(1);
        check(nout == 1 && outif[0] == 2 && get32(outdata[0] + 12) == R1 && get16(outdata[0] + 2) == 20 + len &&
              sums_ok(outdata[0]), "the reassembled datagram leaves translated, checksum right");
    }

    /* the table full: a new connection is refused, counted */
    pf_ioctl(SIOCPFCLRSTATES, 0);
    for (long i = 0; i < PF_NSTATES; i++) {
        udp_pkt(A, 10000 + i % 50000, ipnum(172, 16, (int)(i / 250), (int)(i % 250 + 1)), 53, 0);
        rx(1);
    }
    check(states() == PF_NSTATES, "the table fills to its limit");
    udp_pkt(A, 9, W, 53, 0);
    rx(1);
    {
        struct pf_ioc_status st;
        pf_ioctl(SIOCPFSTATUS, (long)&st);
        check(nout == 0 && st.state_limit > 0, "past the limit a new connection is blocked and counted");
    }

    pf_ioctl(SIOCPFSTOP, 0);
    tables_free();
    if (fails) { printf("FAIL pf host: %d of %d checks\n", fails, checks); return 1; }
    printf("ok   pf host: NAT for TCP, UDP and echo, ICMP errors back, rdr, block and return, quick and last match, "
           "own packets, expiry, fragments, the state limit (%d checks)\n", checks);
    return 0;
}
