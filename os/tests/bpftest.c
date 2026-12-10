/* bpftest - /dev/bpf in the emulator's user network: bindings, records,
 * classic filters, timeouts, immediate and non-blocking reads, poll,
 * injection, drops, loopback directions and permissions. */
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <net/if.h>
#include <net/bpf.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define GW 167772674L          /* 10.0.2.2 */
#define DNS 167772675L         /* 10.0.2.3 */
#define LOOP 2130706433L       /* 127.0.0.1 */
#define BLEN 2048

static int failures;
#define CHECK(x, msg) do { \
    if (!(x)) { printf("not ok %d: %s (line %d, errno %d)\n", ++failures, msg, __LINE__, errno); } \
} while (0)

static union { long align; unsigned char b[BLEN]; } capu;
#define capbuf capu.b

static unsigned int be16(unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }

static void address(struct sockaddr_in *a, long ip, int port)
{
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_addr.s_addr = htonl((in_addr_t)ip);
    a->sin_port = htons((in_port_t)port);
}

static int open_bpf(const char *ifname, u_int blen)
{
    int fd = open("/dev/bpf", O_RDWR);
    if (fd < 0) return -1;
    if (blen && ioctl(fd, BIOCSBLEN, &blen) < 0) { close(fd); return -1; }
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    if (ioctl(fd, BIOCSETIF, &ifr) < 0) { close(fd); return -1; }
    return fd;
}

static int set_filter(int fd, struct bpf_insn *insns, u_int len)
{
    struct bpf_program p;
    p.bf_len = len;
    p.bf_insns = insns;
    return ioctl(fd, BIOCSETF, &p);
}

static int accept_all(int fd)
{
    struct bpf_insn all[] = { BPF_STMT(BPF_RET|BPF_K, 1500) };
    return set_filter(fd, all, 1);
}

static int reject_all(int fd)
{
    struct bpf_insn none[] = { BPF_STMT(BPF_RET|BPF_K, 0) };
    return set_filter(fd, none, 1);
}

static int udp53_filter(int fd)
{
    struct bpf_insn udp53[] = {
        BPF_STMT(BPF_LD|BPF_H|BPF_ABS, 12),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 0x86dd, 0, 6),
        BPF_STMT(BPF_LD|BPF_B|BPF_ABS, 20),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 17, 0, 15),
        BPF_STMT(BPF_LD|BPF_H|BPF_ABS, 54),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 53, 12, 0),
        BPF_STMT(BPF_LD|BPF_H|BPF_ABS, 56),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 53, 10, 11),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 0x0800, 0, 10),
        BPF_STMT(BPF_LD|BPF_B|BPF_ABS, 23),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 17, 0, 8),
        BPF_STMT(BPF_LD|BPF_H|BPF_ABS, 20),
        BPF_JUMP(BPF_JMP|BPF_JSET|BPF_K, 0x1fff, 6, 0),
        BPF_STMT(BPF_LDX|BPF_B|BPF_MSH, 14),
        BPF_STMT(BPF_LD|BPF_H|BPF_IND, 14),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 53, 2, 0),
        BPF_STMT(BPF_LD|BPF_H|BPF_IND, 16),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, 53, 0, 1),
        BPF_STMT(BPF_RET|BPF_K, 1500),
        BPF_STMT(BPF_RET|BPF_K, 0)
    };
    return set_filter(fd, udp53, sizeof udp53 / sizeof udp53[0]);
}

static void nonblock(int fd, int on)
{
    int v = on;
    if (ioctl(fd, FIONBIO, &v) < 0) CHECK(0, "FIONBIO");
}

static long udp_send(long ip, int port, int len)
{
    char payload[256];
    for (int i = 0; i < len && i < (int)sizeof payload; i++) payload[i] = (char)(i * 7 + port);
    struct sockaddr_in a;
    address(&a, ip, port);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    long r = sendto(s, payload, len, 0, (struct sockaddr *)&a, sizeof a);
    close(s);
    return r;
}

static long ping_send(void)
{
    unsigned char icmp[8] = {8, 0, 0, 0, 0, 1, 0, 1};
    unsigned int sum = 0;
    for (int i = 0; i < 8; i += 2) sum += ((unsigned int)icmp[i] << 8) + icmp[i + 1];
    sum = (sum >> 16) + (sum & 0xffff);
    sum = 0xffff - ((sum >> 16) + (sum & 0xffff));
    icmp[2] = (unsigned char)(sum >> 8);
    icmp[3] = (unsigned char)sum;
    struct sockaddr_in a;
    address(&a, GW, 0);
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (s < 0) return -1;
    long r = sendto(s, icmp, sizeof icmp, 0, (struct sockaddr *)&a, sizeof a);
    close(s);
    return r;
}

static void tcp_syn(void)
{
    struct sockaddr_in a;
    address(&a, GW, 9);
    int s = socket(AF_INET, SOCK_STREAM|SOCK_NONBLOCK, 0);
    if (s < 0) return;
    (void)connect(s, (struct sockaddr *)&a, sizeof a);
    close(s);
}

struct scan {
    int records, bad, icmp, tcp, udp53, udp54, custom;
    long sec, usec;
};

static struct scan scan_records(unsigned char *buf, long n)
{
    struct scan r;
    memset(&r, 0, sizeof r);
    long off = 0, lastsec = 0, lastusec = 0;
    while (off < n) {
        struct bpf_hdr *h = (struct bpf_hdr *)(buf + off);
        unsigned char *p;
        r.records++;
        if (off % BPF_ALIGNMENT || h->bh_hdrlen >= h->bh_caplen || h->bh_caplen > h->bh_datalen ||
            h->bh_tstamp.tv_usec < 0 || h->bh_tstamp.tv_usec >= 1000000) r.bad++;
        p = buf + off + h->bh_hdrlen;
        if (h->bh_caplen >= 14) {
            unsigned int type = be16(p + 12);
            if (type == 0x0800 && h->bh_caplen >= 34) {
                int ihl = (p[14] & 15) * 4;
                if (ihl >= 20 && h->bh_caplen >= 14 + ihl) {
                    int proto = p[23];
                    if (proto == 1) r.icmp++;
                    if (proto == 6) r.tcp++;
                    if (proto == 17 && h->bh_caplen >= 14 + ihl + 4) {
                        int sp = be16(p + 14 + ihl);
                        int dp = be16(p + 14 + ihl + 2);
                        if (sp == 53 || dp == 53) r.udp53++;
                        if (sp == 54 || dp == 54) r.udp54++;
                    }
                }
            }
            if (type == 0x88b5 && h->bh_caplen >= 20 && p[14] == 0xa5) r.custom++;
        }
        if (lastsec && (h->bh_tstamp.tv_sec < lastsec ||
            (h->bh_tstamp.tv_sec == lastsec && h->bh_tstamp.tv_usec < lastusec))) r.bad++;
        lastsec = h->bh_tstamp.tv_sec;
        lastusec = h->bh_tstamp.tv_usec;
        r.sec = lastsec;
        r.usec = lastusec;
        long step = BPF_WORDALIGN((long)h->bh_caplen + h->bh_hdrlen);
        if (step <= 0) { r.bad++; break; }
        if (step > n - off) step = n - off;   /* no padding after the last record */
        off += step;
    }
    if (off != n) r.bad++;
    return r;
}

static long capture_read(int fd, unsigned char *buf, u_int blen)
{
    return read(fd, buf, blen);
}

static void test_open_and_ioctl(void)
{
    int st = 0;
    long child = fork();
    if (child == 0) {
        setuid(1000);
        int fd = open("/dev/bpf", O_RDWR);
        _exit(fd < 0 && (errno == EACCES || errno == EPERM) ? 0 : 1);
    }
    if (child > 0) waitpid((int)child, &st, 0);
    CHECK(child > 0 && st == 0, "non-root open fails");

    int fd = open("/dev/bpf", O_RDWR);
    CHECK(fd >= 0, "root open");
    if (fd < 0) exit(1);
    struct bpf_version v = {0, 0};
    CHECK(ioctl(fd, BIOCVERSION, &v) == 0 && v.bv_major == BPF_MAJOR_VERSION && v.bv_minor == BPF_MINOR_VERSION,
          "BIOCVERSION");
    u_int len = 1;
    CHECK(ioctl(fd, BIOCSBLEN, &len) == 0 && len == BPF_MINBUFSIZE, "BIOCSBLEN clamps small buffers");
    len = BLEN;
    CHECK(ioctl(fd, BIOCSBLEN, &len) == 0 && len == BLEN, "BIOCSBLEN");
    u_int got = 0;
    CHECK(ioctl(fd, BIOCGBLEN, &got) == 0 && got == BLEN, "BIOCGBLEN");
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    strcpy(ifr.ifr_name, "no-such-if");
    errno = 0;
    CHECK(ioctl(fd, BIOCSETIF, &ifr) < 0 && errno == ENXIO, "unknown interface gives ENXIO");
    memset(&ifr, 0, sizeof ifr);
    strcpy(ifr.ifr_name, "eth0");
    CHECK(ioctl(fd, BIOCSETIF, &ifr) == 0, "BIOCSETIF eth0");
    memset(&ifr, 0, sizeof ifr);
    CHECK(ioctl(fd, BIOCGETIF, &ifr) == 0 && !strcmp(ifr.ifr_name, "eth0"), "BIOCGETIF");
    u_int dlt = 0;
    CHECK(ioctl(fd, BIOCGDLT, &dlt) == 0 && dlt == DLT_EN10MB, "BIOCGDLT Ethernet");
    CHECK(ioctl(fd, BIOCSDLT, &dlt) == 0, "BIOCSDLT accepts Ethernet");
    dlt = DLT_NULL;
    errno = 0;
    CHECK(ioctl(fd, BIOCSDLT, &dlt) < 0 && errno == EINVAL, "BIOCSDLT rejects another link type");
    struct bpf_dltlist dl;
    memset(&dl, 0, sizeof dl);
    CHECK(ioctl(fd, BIOCGDLTLIST, &dl) == 0 && dl.bfl_len == 1, "BIOCGDLTLIST length");
    u_int list[2] = {0, 0};
    dl.bfl_len = 2;
    dl.bfl_list = list;
    CHECK(ioctl(fd, BIOCGDLTLIST, &dl) == 0 && dl.bfl_len == 1 && list[0] == DLT_EN10MB, "BIOCGDLTLIST value");
    struct timeval tv = {0, 250000};
    CHECK(ioctl(fd, BIOCSRTIMEOUT, &tv) == 0, "BIOCSRTIMEOUT");
    memset(&tv, 0, sizeof tv);
    CHECK(ioctl(fd, BIOCGRTIMEOUT, &tv) == 0 && tv.tv_sec == 0 && tv.tv_usec == 250000, "BIOCGRTIMEOUT");
    u_int one = 1, zero = 0;
    CHECK(ioctl(fd, BIOCSHDRCMPLT, &one) == 0, "BIOCSHDRCMPLT");
    CHECK(ioctl(fd, BIOCGHDRCMPLT, &one) == 0 && one == 1, "BIOCGHDRCMPLT");
    CHECK(ioctl(fd, BIOCSDIRECTION, &zero) == 0, "BIOCSDIRECTION");
    CHECK(ioctl(fd, BIOCGDIRECTION, &one) == 0 && one == BPF_D_IN, "BIOCGDIRECTION");
    one = BPF_D_INOUT;
    CHECK(ioctl(fd, BIOCSDIRECTION, &one) == 0, "direction back to inout");
    CHECK(ioctl(fd, BIOCPROMISC, 0) == 0, "BIOCPROMISC");
    CHECK(ioctl(fd, BIOCFLUSH, 0) == 0, "BIOCFLUSH");
    close(fd);
}

static void test_records_and_stats(void)
{
    int fd = open_bpf("eth0", BLEN);
    CHECK(fd >= 0, "bind eth0 for records");
    if (fd < 0) return;
    CHECK(accept_all(fd) == 0, "accept-all filter");
    struct timeval tv = {1, 0};
    ioctl(fd, BIOCSRTIMEOUT, &tv);
    ioctl(fd, BIOCFLUSH, 0);
    CHECK(ping_send() == 8, "send an ICMP echo");
    CHECK(udp_send(DNS, 53, 32) == 32, "send a UDP datagram");
    tcp_syn();
    nonblock(fd, 1);
    long n = capture_read(fd, capbuf, BLEN);
    CHECK(n > 0, "non-blocking read rotates a partial buffer");
    struct scan r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.records >= 3, "several bpf_hdr records in one buffer");
    CHECK(!r.bad, "record headers, alignment and timestamps");
    /* a send that missed the ARP cache is lost (the stack sends the ARP
     * request, not the frame): send again what is still missing and read
     * with the 1 s timeout, 3 rounds at most */
    nonblock(fd, 0);
    for (int tries = 0; tries < 3 && (!r.icmp || !r.udp53 || !r.tcp); tries++) {
        if (!r.icmp) ping_send();
        if (!r.udp53) udp_send(DNS, 53, 32);
        if (!r.tcp) tcp_syn();
        long m = capture_read(fd, capbuf, BLEN);
        if (m <= 0) continue;
        struct scan more = scan_records(capbuf, m);
        r.records += more.records;
        r.bad |= more.bad;
        r.icmp += more.icmp;
        r.udp53 += more.udp53;
        r.tcp += more.tcp;
    }
    CHECK(r.icmp > 0, "ICMP record captured");
    CHECK(r.udp53 > 0, "UDP record captured");
    CHECK(r.tcp > 0, "TCP SYN record captured");
    struct bpf_stat st;
    memset(&st, 0, sizeof st);
    CHECK(ioctl(fd, BIOCGSTATS, &st) == 0 && st.bs_recv >= (u_int)r.records && st.bs_drop == 0, "BIOCGSTATS");
    close(fd);
}

static void test_filters(void)
{
    int fd = open_bpf("eth0", BLEN);
    CHECK(fd >= 0, "bind eth0 for filters");
    if (fd < 0) return;
    CHECK(udp53_filter(fd) == 0, "hand-written udp port 53 filter");
    udp_send(DNS, 54, 24);
    udp_send(DNS, 53, 24);
    nonblock(fd, 1);
    long n = capture_read(fd, capbuf, BLEN);
    CHECK(n > 0, "udp port 53 filter has a hit");
    struct scan r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.udp53 > 0 && r.udp54 == 0, "filter hit and miss");
    udp_send(DNS, 53, 24);
    struct bpf_insn none[] = { BPF_STMT(BPF_RET|BPF_K, 0) };
    struct bpf_program np;
    np.bf_len = 1;
    np.bf_insns = none;
    CHECK(ioctl(fd, BIOCSETFNR, &np) == 0, "BIOCSETFNR reject-all filter");
    n = capture_read(fd, capbuf, BLEN);
    CHECK(n > 0, "BIOCSETFNR does not flush the hold buffer");
    udp_send(DNS, 53, 24);
    errno = 0;
    n = capture_read(fd, capbuf, BLEN);
    CHECK(n < 0 && errno == EAGAIN, "reject-all leaves nothing to read");
    struct bpf_stat st;
    memset(&st, 0, sizeof st);
    CHECK(ioctl(fd, BIOCGSTATS, &st) == 0 && st.bs_recv > 0 && st.bs_drop == 0,
          "stats count packets handed to a rejecting filter");
    struct bpf_insn badmem[] = {
        BPF_STMT(BPF_LD|BPF_W|BPF_MEM, BPF_MEMWORDS),
        BPF_STMT(BPF_RET|BPF_K, 0)
    };
    errno = 0;
    CHECK(set_filter(fd, badmem, 2) < 0 && errno == EINVAL, "out-of-range scratch memory is rejected");
    struct bpf_insn badjump[] = {
        BPF_STMT(BPF_JMP|BPF_JA, 1),
        BPF_STMT(BPF_RET|BPF_K, 0)
    };
    errno = 0;
    CHECK(set_filter(fd, badjump, 2) < 0 && errno == EINVAL, "a jump past the program is rejected");
    struct bpf_insn beyond[] = {
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS, 60000),
        BPF_STMT(BPF_RET|BPF_A, 0)
    };
    CHECK(set_filter(fd, beyond, 2) == 0, "out-of-range packet load filter installs");
    udp_send(DNS, 53, 24);
    errno = 0;
    n = capture_read(fd, capbuf, BLEN);
    CHECK(n < 0 && errno == EAGAIN, "out-of-range packet load rejects the packet");
    close(fd);
}

static long msec_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void test_timeout_immediate_poll(void)
{
    int fd = open_bpf("eth0", BLEN);
    CHECK(fd >= 0, "bind eth0 for timeout");
    if (fd < 0) return;
    /* nothing at all passes while the empty read is timed: a late answer
     * to an earlier test's packet would otherwise end it */
    reject_all(fd);
    struct timeval tv = {0, 100000};
    ioctl(fd, BIOCSRTIMEOUT, &tv);
    ioctl(fd, BIOCFLUSH, 0);
    long t0 = msec_now();
    long n = capture_read(fd, capbuf, BLEN);
    long elapsed = msec_now() - t0;
    CHECK(n == 0 && elapsed >= 80 && elapsed < 2000, "read timeout with no packets");
    accept_all(fd);
    ioctl(fd, BIOCFLUSH, 0);
    udp_send(DNS, 53, 24);
    t0 = msec_now();
    n = capture_read(fd, capbuf, BLEN);
    elapsed = msec_now() - t0;
    CHECK(n > 0 && elapsed >= 80 && elapsed < 2000, "read timeout returns a partial buffer");
    tv.tv_sec = tv.tv_usec = 0;
    ioctl(fd, BIOCSRTIMEOUT, &tv);
    u_int one = 1;
    CHECK(ioctl(fd, BIOCIMMEDIATE, &one) == 0, "BIOCIMMEDIATE");
    struct pollfd pfd = {fd, POLLIN, 0};
    /* the name server's answer to the packet above may still come: let
     * the line go quiet for half a second, then start empty */
    while (poll(&pfd, 1, 500) == 1 && capture_read(fd, capbuf, BLEN) > 0)
        ;
    ioctl(fd, BIOCFLUSH, 0);
    pfd.revents = 0;
    CHECK(poll(&pfd, 1, 0) == 0, "poll is not readable before a packet");
    udp_send(DNS, 53, 24);
    pfd.revents = 0;
    int ready = poll(&pfd, 1, 0);
    CHECK(ready == 1 && (pfd.revents & POLLIN), "poll reports a captured packet");
    int avail = 0;
    CHECK(ioctl(fd, FIONREAD, &avail) == 0 && avail > 0, "FIONREAD");
    if (ready == 1) {
        /* FIONREAD is a snapshot: the name server's answer to the packet
         * (port 53 too) can be captured before the read, which in
         * immediate mode then returns both */
        n = capture_read(fd, capbuf, BLEN);
        CHECK(n > 0 && n >= avail, "immediate-mode read");
    }
    nonblock(fd, 1);
    /* the name server's answer can also come after that read: take what
     * arrives within half a second, then the buffer is empty */
    while (poll(&pfd, 1, 500) == 1 && capture_read(fd, capbuf, BLEN) > 0)
        ;
    errno = 0;
    CHECK(capture_read(fd, capbuf, BLEN) < 0 && errno == EAGAIN, "empty non-blocking read");
    udp_send(DNS, 53, 24);
    errno = 0;
    CHECK(capture_read(fd, capbuf, BLEN) > 0, "non-blocking read of a partial buffer");
    nonblock(fd, 0);
    close(fd);
}

static void test_loopback_directions(void)
{
    int fd = open_bpf("lo", BLEN);
    CHECK(fd >= 0, "bind lo");
    if (fd < 0) return;
    u_int dlt = 0;
    CHECK(ioctl(fd, BIOCGDLT, &dlt) == 0 && dlt == DLT_EN10MB, "loopback uses Ethernet framing");
    accept_all(fd);
    struct sockaddr_in listener_addr;
    address(&listener_addr, LOOP, 9);
    int listener = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&listener_addr, sizeof listener_addr) == 0,
          "loopback UDP listener");
    u_int one = 1;
    ioctl(fd, BIOCIMMEDIATE, &one);
    ioctl(fd, BIOCFLUSH, 0);
    udp_send(LOOP, 9, 16);
    nonblock(fd, 1);
    long n = capture_read(fd, capbuf, BLEN);
    struct scan r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.records >= 2 && !r.bad, "loopback capture sees transmit and receive");
    u_int dir = BPF_D_IN;
    ioctl(fd, BIOCSDIRECTION, &dir);
    ioctl(fd, BIOCFLUSH, 0);
    udp_send(LOOP, 9, 16);
    n = capture_read(fd, capbuf, BLEN);
    r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.records == 1, "direction in keeps one loopback copy");
    dir = BPF_D_OUT;
    ioctl(fd, BIOCSDIRECTION, &dir);
    ioctl(fd, BIOCFLUSH, 0);
    udp_send(LOOP, 9, 16);
    n = capture_read(fd, capbuf, BLEN);
    r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.records == 1, "direction out keeps one loopback copy");
    nonblock(fd, 0);
    if (listener >= 0) close(listener);
    close(fd);
}

static void test_write_frame(void)
{
    int fd = open_bpf("eth0", BLEN);
    CHECK(fd >= 0, "bind eth0 for write");
    if (fd < 0) return;
    accept_all(fd);
    u_int one = 1;
    ioctl(fd, BIOCIMMEDIATE, &one);
    ioctl(fd, BIOCSHDRCMPLT, &one);
    ioctl(fd, BIOCFLUSH, 0);
    unsigned char frame[60];
    memset(frame, 0, sizeof frame);
    memset(frame, 0xff, 6);
    frame[6] = 2; frame[7] = 3; frame[8] = 4; frame[9] = 5; frame[10] = 6; frame[11] = 7;
    frame[12] = 0x88; frame[13] = 0xb5;
    frame[14] = 0xa5;
    CHECK(write(fd, frame, sizeof frame) == (long)sizeof frame, "write a whole frame");
    nonblock(fd, 1);
    long n = capture_read(fd, capbuf, BLEN);
    struct scan r = n > 0 ? scan_records(capbuf, n) : (struct scan){0};
    CHECK(r.custom == 1, "written frame is captured");
    nonblock(fd, 0);
    close(fd);
}

static void test_overrun(void)
{
    int fd = open_bpf("eth0", 256);
    CHECK(fd >= 0, "bind eth0 with a small buffer");
    if (fd < 0) return;
    accept_all(fd);
    ioctl(fd, BIOCFLUSH, 0);
    for (int i = 0; i < 24; i++) udp_send(DNS, 53, 20);
    struct bpf_stat st;
    memset(&st, 0, sizeof st);
    CHECK(ioctl(fd, BIOCGSTATS, &st) == 0 && st.bs_recv >= 24 && st.bs_drop > 0,
          "a full capture buffer counts drops");
    close(fd);
}

int main(void)
{
    test_open_and_ioctl();
    test_records_and_stats();
    test_filters();
    test_timeout_immediate_poll();
    test_loopback_directions();
    test_write_frame();
    test_overrun();
    if (failures) {
        printf("bpftest: %d failure(s)\n", failures);
        return 1;
    }
    printf("bpftest: ok\n");
    return 0;
}
