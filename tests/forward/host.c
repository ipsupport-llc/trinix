/* Host test of inet4's forwarding path, with stand-ins for the kernel
 * (tests/lib/inet4host.h). */
#include "../lib/inet4host.h"

static long ipnum(int a, int b, int c, int d)
{
    return ((a * 256L + b) * 256 + c) * 256 + d;
}

/* A packet from A or B, as an Ethernet frame for ip_rx. tot is the IP length. */
static void receive(int ifindex, long src, long dst, long ttl, long bits, long proto, long tot)
{
    static u8 f[1600];
    u8 *p = f + ETH_HLEN;
    memset(f, 0, sizeof f);
    p[0] = 0x45;
    put16(p + 2, tot);
    put16(p + 4, 1234);
    put16(p + 6, bits);
    p[8] = (u8)ttl;
    p[9] = (u8)proto;
    put32(p + 12, src);
    put32(p + 16, dst);
    for (long i = 20; i < tot; i++) p[i] = (u8)i;
    if (proto == 1) { p[20] = 3; p[21] = 0; }       /* an ICMP error */
    ip_checksum(p, 20);
    nout = 0;
    ip_rx(ifindex, f, ETH_HLEN + tot);
}

static int checksum_ok(u8 *p)
{
    return net_csum_fold(net_csum(p, 20, 0)) == 0;
}

static void require(int x, const char *what)
{
    if (!x) {
        printf("forward host: %s\n", what);
        exit(1);
    }
}

int main(void)
{
    long a = ipnum(10, 1, 0, 2), r1 = ipnum(10, 1, 0, 1);
    long b = ipnum(10, 2, 0, 2), r2 = ipnum(10, 2, 0, 1);
    u8 mac[6] = { 2, 3, 4, 5, 6, 7 };
    if (mod_init() != 0) return 1;
    ifc[1].addr = r1;
    ifc[1].mask = 0xffffff00L;
    ifc[2].addr = r2;
    ifc[2].mask = 0xffffff00L;
    arp_learn(1, a, mac, 1);
    arp_learn(2, b, mac, 1);

    receive(1, a, b, 64, 0, 17, 64);
    require(nout == 0, "forwarding was on by default");
    ip_forwarding = 1;
    receive(1, a, b, 64, 0, 17, 64);
    require(nout == 1 && outif[0] == 2 && outlen[0] == 64, "no forwarded datagram");
    require(outdata[0][8] == 63 && checksum_ok(outdata[0]), "TTL or header checksum");
    require(get32(outdata[0] + 12) == a && get32(outdata[0] + 16) == b, "addresses changed");

    receive(1, a, ipnum(10, 3, 0, 9), 64, 0, 17, 64);
    require(nout == 1 && outif[0] == 1 && outdata[0][9] == 1, "no net-unreachable error");
    require(outdata[0][20] == 3 && outdata[0][21] == 0, "wrong net-unreachable ICMP");
    require(get32(outdata[0] + 12) == r1 && get32(outdata[0] + 16) == a, "wrong ICMP addresses");

    receive(1, a, b, 1, 0, 17, 64);
    require(nout == 1 && outif[0] == 1 && outdata[0][20] == 11 && outdata[0][21] == 0,
            "no time-exceeded error");

    eth[2].mtu = 576;
    receive(1, a, b, 64, 16384, 17, 1000);
    require(nout == 1 && outif[0] == 1 && outdata[0][20] == 3 && outdata[0][21] == 4,
            "no fragmentation-needed error");
    require(get16(outdata[0] + 26) == 576, "wrong next-hop MTU");

    receive(1, a, b, 64, 0, 17, 1000);
    require(nout == 2 && outif[0] == 2 && outif[1] == 2, "datagram not fragmented");
    require(outlen[0] == 572 && outlen[1] == 448, "wrong forwarded fragment lengths");
    require(get16(outdata[0] + 6) == 8192 && get16(outdata[1] + 6) == 69, "wrong fragment offsets or flags");
    require(outdata[0][8] == 63 && outdata[1][8] == 63, "fragment TTLs");

    receive(1, ipnum(127, 0, 0, 1), b, 64, 0, 17, 64);
    require(nout == 0, "loopback source forwarded");

    receive(1, a, b, 1, 0, 1, 64);
    require(nout == 0, "ICMP error answered with an ICMP error");
    require(ipstat_forwarded == 2 && ipstat_noroute == 1 && ipstat_ttl == 2, "wrong counters");

    tables_free();
    printf("ok   forward host: TTL, ICMP errors, fragmentation, source filter and counters\n");
    return 0;
}
