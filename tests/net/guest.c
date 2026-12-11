/* tests/net/guest.c - bare-metal NIC and gateway test (no kernel), for
 * both machines: built with trc and linked with tests/cc/crt.tas (trivm)
 * or tests/rv64/cc/crt.tas (riscv64); run.sh runs it as
 * trivm [-m rv64] -n -N 0:7777 -B "UDPPORT TCPPORT CLOSEDPORT" with echo
 * servers on the host. All arithmetic is plain long with / and %, no bit
 * ops. */
int putchar(int c);
void wfi(void);                      /* wfi.tas */

/* device register k: at -k on trivm, at 0x10000000 + 8k on riscv64
 * (docs/ISA-RV64.md); the numbers are the same */
#ifdef __riscv
#define MMIO(k) (*(volatile long *)(0x10000000L + 8 * (k)))
#else
#define MMIO(k) (*(long *)(-(k)))
#endif
#define R_CONSTAT 2
#define R_IPEND  21
#define R_IACK   22
#define R_CLOCK  61
#define R_BOOTARGS 67
#define NET_MACLO 80
#define NET_MACHI 81
#define NET_TXADDR 82
#define NET_TXLEN 83
#define NET_RXADDR 84
#define NET_RXLEN 85
#define NET_RXCTL 86
#define NET_STAT 87

#define M16 65536
#define M32 4294967296

unsigned char tx[1514], rx[1514];
char bulk[2700];
long udpport, tcpport, closedport;
unsigned char mymac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
unsigned char gwmac[6] = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };
long fails;

void pstr(char *s) { while (*s) putchar(*s++); }
void pnum(long n)
{
    char b[30];
    int i = 0;
    if (n < 0) { putchar('-'); n = -n; }
    do { b[i++] = '0' + n % 10; n /= 10; } while (n);
    while (i > 0) putchar(b[--i]);
}
void check(char *what, long ok)
{
    pstr(what);
    pstr(ok ? " ok\n" : " FAILED\n");
    if (!ok) fails++;
}

long g16(unsigned char *p) { return p[0] * 256 + p[1]; }
long g32(unsigned char *p) { return g16(p) * M16 + g16(p + 2); }
void p16(unsigned char *p, long v) { v = v % M16; p[0] = v / 256; p[1] = v % 256; }
void p32(unsigned char *p, long v) { v = (v % M32 + M32) % M32; p16(p, v / M16); p16(p + 2, v % M16); }
long ip4(long a, long b, long c, long d) { return ((a * 256 + b) * 256 + c) * 256 + d; }

long csum(long sum, unsigned char *p, long n)
{
    long i;
    for (i = 0; i + 1 < n; i += 2) sum += g16(p + i);
    if (n % 2) sum += p[n - 1] * 256;
    while (sum >= M16) sum = sum % M16 + sum / M16;
    return sum;
}
long fold(long sum) { return 65535 - csum(sum, 0, 0); }
long pseudo(long src, long dst, long proto, long len)
{
    return src / M16 + src % M16 + dst / M16 + dst % M16 + proto + len;
}

void send(long len) { MMIO(NET_TXADDR) = (long)tx; MMIO(NET_TXLEN) = len; }

/* the next frame within ms, 0 if none; checks and acknowledges IRQ 4 */
long irqbad;
long recv(long ms)
{
    long t = MMIO(R_CLOCK) + ms, n;
    MMIO(NET_RXADDR) = (long)rx;
    MMIO(NET_RXCTL) = 1;
    while ((n = MMIO(NET_RXLEN)) == 0)
        if (MMIO(R_CLOCK) > t) return 0;
    if (MMIO(R_IPEND) != 4) irqbad++;
    MMIO(R_IACK) = 4;
    if (MMIO(R_IPEND) != 0) irqbad++;
    return n;
}

/* Ethernet + IPv4 header in tx; returns the payload offset */
long ipid = 100;
void eth(long type)
{
    long i;
    for (i = 0; i < 6; i++) { tx[i] = gwmac[i]; tx[6 + i] = mymac[i]; }
    p16(tx + 12, type);
}
void iphdr(long dst, long proto, long plen)
{
    long i;
    unsigned char *h = tx + 14;
    eth(0x0800);
    for (i = 0; i < 20; i++) h[i] = 0;
    h[0] = 0x45;
    p16(h + 2, 20 + plen);
    p16(h + 4, ipid++);
    h[8] = 64;
    h[9] = proto;
    p32(h + 12, ip4(10, 0, 2, 15));
    p32(h + 16, dst);
    p16(h + 10, fold(csum(0, h, 20)));
}

/* a received IPv4 frame: header checksum good, for us, of this protocol;
 * returns the payload length (0 = not that) */
long ipok(long n, long proto)
{
    unsigned char *h = rx + 14;
    if (n < 34 || g16(rx + 12) != 0x0800 || h[9] != proto) return 0;
    if (fold(csum(0, h, 20)) != 0 || g32(h + 16) != ip4(10, 0, 2, 15)) return 0;
    return g16(h + 2) - 20;
}

long ping(long dst, long seq, long badip)
{
    unsigned char *m = tx + 34;
    char *msg = "trivm ping";
    long i, n, len = 8 + 10;
    iphdr(dst, 1, len);
    m[0] = 8; m[1] = 0;
    p16(m + 2, 0);
    p16(m + 4, 0x1234);
    p16(m + 6, seq);
    for (i = 0; i < 10; i++) m[8 + i] = msg[i];
    p16(m + 2, fold(csum(0, m, len)));
    if (badip) tx[24] = (tx[24] + 1) % 256;
    send(14 + 20 + len);
    /* a reply that should come gets 3 s: the host's ICMP socket answers
     * late on a loaded machine (a release run with every suite at once),
     * and one that came after the wait would also take a place in the
     * NIC's queue from the next check; a prompt reply returns at once.
     * One that should not come (a bad checksum) is waited for 500 ms:
     * the host side's forward check runs against a clock meanwhile */
    while ((n = recv(badip ? 500 : 3000)) != 0) {
        long pl = ipok(n, 1);
        unsigned char *r = rx + 34;
        if (!pl || g32(rx + 26) != dst || r[0] != 0) continue;
        if (fold(csum(0, r, pl)) != 0 || pl != len || g16(r + 4) != 0x1234 || g16(r + 6) != seq) return 0;
        for (i = 0; i < 10; i++) if (r[8 + i] != msg[i]) return 0;
        return 1;
    }
    return 0;
}

void udp(long dst, long sport, long dport, char *msg)
{
    unsigned char *u = tx + 34;
    long i, n = 0;
    while (msg[n]) n++;
    iphdr(dst, 17, 8 + n);
    p16(u, sport);
    p16(u + 2, dport);
    p16(u + 4, 8 + n);
    p16(u + 6, 0);
    for (i = 0; i < n; i++) u[8 + i] = msg[i];
    p16(u + 6, fold(csum(pseudo(ip4(10, 0, 2, 15), dst, 17, 8 + n), u, 8 + n)));
    send(42 + n);
}

/* the frame in rx is a UDP reply from src:sport to dport carrying msg */
long udpis(long n, long src, long sport, long dport, char *msg)
{
    long pl = ipok(n, 17), i, k = 0;
    unsigned char *u = rx + 34;
    while (msg[k]) k++;
    if (!pl || g32(rx + 26) != src || g16(u) != sport || g16(u + 2) != dport || pl != 8 + k) return 0;
    if (g16(u + 6) && fold(csum(pseudo(src, ip4(10, 0, 2, 15), 17, pl), u, pl)) != 0) return 0;
    for (i = 0; i < k; i++) if (u[8 + i] != msg[i]) return 0;
    return 1;
}

/* wait for that UDP reply, passing over other frames (the port
 * forward's SYN may come in between: it is sent again) */
long udpwait(long src, long sport, long dport, char *msg)
{
    long t = MMIO(R_CLOCK) + 1000, n;
    while (MMIO(R_CLOCK) <= t && (n = recv(t - MMIO(R_CLOCK) + 1)) != 0)
        if (udpis(n, src, sport, dport, msg)) return 1;
    return 0;
}

/* ---- TCP ---- */
long trip, trport, tlport, tseq, tack;      /* our side: seq to send, ack to send */

void tcpseg(long flags, char *data, long n)
{
    unsigned char *t = tx + 34;
    long i, hl = flags % 4 >= 2 ? 24 : 20;     /* SYN carries MSS 1000 */
    iphdr(trip, 6, hl + n);
    p16(t, tlport);
    p16(t + 2, trport);
    p32(t + 4, tseq);
    p32(t + 8, tack);
    t[12] = hl / 4 * 16;
    t[13] = flags;
    p16(t + 14, 8000);
    p16(t + 16, 0);
    p16(t + 18, 0);
    if (hl == 24) { t[20] = 2; t[21] = 4; p16(t + 22, 1000); }
    for (i = 0; i < n; i++) t[hl + i] = data[i];
    p16(t + 16, fold(csum(pseudo(ip4(10, 0, 2, 15), trip, 6, hl + n), t, hl + n)));
    send(34 + hl + n);
}

/* receive a segment of our connection: returns its length + 1 (0 = none);
 * rseq, rack, rflags, rdata, rmss and rhl describe it */
long rseq, rack, rflags, rmss, rhl;
unsigned char *rdata;
long tcprecv(long ms)
{
    long t = MMIO(R_CLOCK) + ms, n;
    while (MMIO(R_CLOCK) <= t && (n = recv(t - MMIO(R_CLOCK) + 1)) != 0) {
        long pl = ipok(n, 6);
        unsigned char *s = rx + 34;
        long hl;
        if (!pl || g32(rx + 26) != trip || g16(s) != trport || g16(s + 2) != tlport) continue;
        if (fold(csum(pseudo(trip, ip4(10, 0, 2, 15), 6, pl), s, pl)) != 0) { pstr("bad tcp csum\n"); continue; }
        hl = s[12] / 16 * 4;
        rhl = hl;
        rseq = g32(s + 4);
        rack = g32(s + 8);
        rflags = s[13];
        rmss = hl >= 24 && s[20] == 2 ? g16(s + 22) : 0;
        rdata = s + hl;
        return pl - hl + 1;
    }
    return 0;
}

#define FIN 1
#define SYN 2
#define RST 4
#define PSH 8
#define ACK 16
#define has(f) (rflags / (f) % 2)

long same(unsigned char *a, char *b, long n)
{
    long i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

void tcp_client(void)
{
    long n, ok, t0, t1, i, got;
    char *msg = "hello over tcp";
    trip = ip4(10, 0, 2, 2); trport = tcpport; tlport = 40001;
    tseq = 1000000; tack = 0;
    tcpseg(SYN, 0, 0);
    n = tcprecv(2000);
    ok = n == 1 && has(SYN) && has(ACK) && rack == tseq + 1 && rmss == 1460;
    check("tcp syn-ack", ok && rhl == 24);         /* our SYN did not offer window scaling */
    tseq = tseq + 1;
    tack = (rseq + 1) % M32;
    tcpseg(ACK, 0, 0);
    t0 = MMIO(R_CLOCK);
    tcpseg(ACK | PSH, msg, 14);
    tseq = tseq + 14;
    /* the echo comes back; not acknowledged, so it must come again */
    ok = 0;
    while ((n = tcprecv(2000)) != 0)
        if (n > 1) { ok = n - 1 == 14 && rseq == tack && same(rdata, msg, 14) && rack == tseq; break; }
    check("tcp echo", ok);
    ok = 0;
    while ((n = tcprecv(2000)) != 0)
        if (n > 1) { ok = n - 1 == 14 && rseq == tack && same(rdata, msg, 14); break; }
    t1 = MMIO(R_CLOCK);
    check("tcp retransmit", ok && t1 - t0 >= 190 && t1 - t0 < 1000);
    tack = (tack + 14) % M32;
    tcpseg(ACK, 0, 0);
    /* 2700 bytes in three segments; the echo comes back in segments of
     * at most our MSS (1000), each acknowledged as it arrives */
    for (i = 0; i < 2700; i++) bulk[i] = 'a' + i % 26;
    for (i = 0; i < 3; i++) { tcpseg(ACK | PSH, bulk + i * 900, 900); tseq = tseq + 900; }
    got = 0;
    ok = 1;
    while (got < 2700 && (n = tcprecv(2000)) != 0) {
        if (n == 1) continue;
        if (rseq != tack) continue;                /* a retransmission we already have */
        if (n - 1 > 1000 || !same(rdata, bulk + got, n - 1)) ok = 0;
        got = got + n - 1;
        tack = (tack + n - 1) % M32;
        tcpseg(ACK, 0, 0);
    }
    check("tcp bulk", ok && got == 2700 && rack == tseq);
    /* we close; the echo server closes too */
    tcpseg(FIN | ACK, 0, 0);
    tseq = tseq + 1;
    ok = 0;
    for (i = 0; i < 4 && (n = tcprecv(2000)) != 0; i++)
        if (has(FIN)) { ok = rseq == tack && rack == tseq; break; }
    tack = (tack + 1) % M32;
    tcpseg(ACK, 0, 0);
    check("tcp close", ok);
    /* a port nobody listens on */
    trport = closedport; tlport = 40002; tseq = 5000;
    tcpseg(SYN, 0, 0);
    n = tcprecv(2000);
    check("tcp refused", n == 1 && has(RST) && has(ACK) && rack == 5001);
}

/* trivm -N FWD:7777: the host connects, the gateway opens towards us */
void tcp_server(void)
{
    long n, ok = 0, i;
    char up[64];
    tlport = 7777; trip = ip4(10, 0, 2, 2);
    while ((n = recv(5000)) != 0) {
        unsigned char *s = rx + 34;
        if (ipok(n, 6) && g16(s + 2) == 7777 && s[13] == SYN) { ok = 1; break; }
    }
    unsigned char *s = rx + 34;
    check("fwd syn", ok && g32(rx + 26) == trip &&
          s[12] == 112 && s[24] == 1 && s[25] == 3 && s[26] == 3 && s[27] == 1);
    if (!ok) return;
    trport = g16(rx + 34);
    tack = (g32(rx + 38) + 1) % M32;
    tseq = 777000;
    tcpseg(SYN | ACK, 0, 0);
    tseq = tseq + 1;
    ok = 0;
    while ((n = tcprecv(3000)) != 0)
        if (n > 1) { ok = rseq == tack; break; }
    check("fwd data", ok);
    if (!ok) return;
    n = n - 1;
    for (i = 0; i < n && i < 64; i++) up[i] = rdata[i] >= 'a' && rdata[i] <= 'z' ? rdata[i] - 32 : rdata[i];
    tack = (tack + n) % M32;
    tcpseg(ACK | PSH, up, n);
    tseq = tseq + n;
    ok = 0;
    for (i = 0; i < 6 && (n = tcprecv(3000)) != 0; i++)
        if (has(FIN)) { ok = rseq == tack && rack == tseq; break; }
    tack = (tack + 1) % M32;
    tcpseg(FIN | ACK, 0, 0);
    tseq = tseq + 1;
    n = tcprecv(2000);
    check("fwd close", ok && n == 1 && has(ACK) && rack == tseq);
}

long bootnum(void)
{
    long v = 0, c;
    while ((c = MMIO(R_BOOTARGS)) == ' ') ;
    while (c >= '0' && c <= '9') { v = v * 10 + c - '0'; c = MMIO(R_BOOTARGS); }
    return v;
}

int main(void)
{
    long n, i, ok;
    unsigned char *a;
    /* stdin (/dev/null) ends and may raise the console IRQ: wait until
     * the machine has seen the end (riscv64 polls the host's stdin once
     * a millisecond), then clear it, so that only IRQ 4 is left */
    while (MMIO(R_CONSTAT) != -1) ;
    MMIO(R_IACK) = 2;
    MMIO(R_BOOTARGS) = 0;
    udpport = bootnum();
    tcpport = bootnum();
    closedport = bootnum();

    check("nic", MMIO(NET_STAT) == 1 && MMIO(NET_MACHI) == 0x5254 && MMIO(NET_MACLO) == 0x123456);

    /* ARP who-has 10.0.2.2, a 42-byte frame; the reply is padded to 60 */
    eth(0x0806);
    for (i = 0; i < 6; i++) tx[i] = 255;
    a = tx + 14;
    p16(a, 1); p16(a + 2, 0x0800); a[4] = 6; a[5] = 4; p16(a + 6, 1);
    for (i = 0; i < 6; i++) { a[8 + i] = mymac[i]; a[18 + i] = 0; }
    p32(a + 14, ip4(10, 0, 2, 15));
    p32(a + 24, ip4(10, 0, 2, 2));
    send(42);
    n = recv(1000);
    a = rx + 14;
    ok = n == 60 && g16(rx + 12) == 0x0806 && g16(a + 6) == 2 && g32(a + 14) == ip4(10, 0, 2, 2)
         && g32(a + 24) == ip4(10, 0, 2, 15) && same(rx, mymac, 6) && same(a + 8, gwmac, 6) && same(a + 18, mymac, 6);
    check("arp", ok);

    check("icmp gateway", ping(ip4(10, 0, 2, 2), 1, 0));
    check("icmp bad ip checksum dropped", !ping(ip4(10, 0, 2, 2), 2, 1));
    check("icmp relay", ping(ip4(127, 0, 0, 1), 3, 0));

    /* two datagrams while the buffer is disarmed: both wait in the NIC */
    udp(ip4(10, 0, 2, 2), 5555, udpport, "first datagram");
    udp(ip4(10, 0, 2, 2), 5555, udpport, "second datagram");
    i = MMIO(R_CLOCK) + 300;
    while (MMIO(R_CLOCK) < i) ;
    ok = udpwait(ip4(10, 0, 2, 2), udpport, 5555, "first datagram");
    check("udp queued while disarmed", ok && udpwait(ip4(10, 0, 2, 2), udpport, 5555, "second datagram"));

    /* RXCTL 0 disarms: the reply must not be written, but wait */
    rx[0] = 77;
    MMIO(NET_RXADDR) = (long)rx;
    MMIO(NET_RXCTL) = 1;
    MMIO(NET_RXCTL) = 0;
    udp(ip4(10, 0, 2, 2), 5557, udpport, "after disarm");
    i = MMIO(R_CLOCK) + 300;
    while (MMIO(R_CLOCK) < i) ;
    ok = MMIO(NET_RXLEN) == 0 && rx[0] == 77 && MMIO(R_IPEND) == 0;
    check("rx disarm", ok && udpwait(ip4(10, 0, 2, 2), udpport, 5557, "after disarm"));

    /* WFI with no timer: the reply wakes the hart (a lost wake-up would
     * show as the 250 ms the emulator sleeps at most) */
    MMIO(NET_RXADDR) = (long)rx;
    MMIO(NET_RXCTL) = 1;
    udp(ip4(10, 0, 2, 2), 5558, udpport, "wake up");
    i = MMIO(R_CLOCK);
    wfi();
    i = MMIO(R_CLOCK) - i;
    n = MMIO(NET_RXLEN);
    ok = n && MMIO(R_IPEND) == 4 && i < 100;
    MMIO(R_IACK) = 4;
    check("wfi woken by a frame", ok && (udpis(n, ip4(10, 0, 2, 2), udpport, 5558, "wake up")
                                         || udpwait(ip4(10, 0, 2, 2), udpport, 5558, "wake up")));

    /* DNS: run.sh points $TRIVM_DNS at the echo server */
    udp(ip4(10, 0, 2, 3), 5556, 53, "dns query");
    check("dns", udpwait(ip4(10, 0, 2, 3), 53, 5556, "dns query"));

    tcp_client();
    tcp_server();
    check("irq 4", irqbad == 0);
    pstr(fails ? "net: FAILED\n" : "net: all ok\n");
    return fails ? 1 : 0;
}
