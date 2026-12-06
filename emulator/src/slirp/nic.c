/* The NIC queues frames under the gateway lock. Only the guest CPU
 * copies frames to or from guest RAM. */
#include "nic.h"
#include "slirp.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <signal.h>
#include <time.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#ifdef __linux__
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#endif

#define RXQ     256               /* frames waiting for an armed buffer */
#define MAXFD   1024
#define MAXFWD  64

struct Net {
    void    *machine;
    int    (*tx)(void *, uint64_t, uint8_t *, int);
    int    (*rx)(void *, uint64_t, const uint8_t *, int);
    void   (*notify)(void *);
    int      ready[2];            /* a wake pair: NIC input wakes the RV64 WFI poll */
    Slirp   *s;
    pthread_mutex_t mu;
    pthread_t thr;
    int      stop, wake[2];       /* a wake pair: the gateway thread's poll */
    uint64_t txaddr, rxaddr;
    int      rxlen;
    int      armed;
    uint8_t (*q)[FRAME_MAX];
    int      qlen[RXQ], qh, qn;
    double   due[RXQ];
    int      delay_ms;
    FILE    *trace;
    double   trace_epoch;
    int      kick;                /* atomic: the guest CPU has something to look at */
    int      tap;                 /* --tap: the TAP device's fd, frames as they are; else -1 */
};

/* --tap NAME: the NIC's frames go to and come from the Linux TAP device
 * NAME instead of the user-mode gateway (slirp); the host does the rest
 * (an address on it, routing, NAT: release/vm/provision.sh) */
static const char *tapname;

int nic_tap_arg(const char *name)
{
#ifdef __linux__
    tapname = name;
    return 1;
#else
    (void)name;
    return 0;
#endif
}

static int tap_open(void)
{
#ifdef __linux__
    struct ifreq ifr;
    int fd = open("/dev/net/tun", O_RDWR);
    if (fd < 0) { perror("trivm: /dev/net/tun"); return -1; }
    memset(&ifr, 0, sizeof ifr);
    ifr.ifr_flags = IFF_TAP | IFF_NO_PI;
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", tapname);
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) { perror("trivm: TUNSETIFF"); close(fd); return -1; }
    return fd;
#else
    return -1;
#endif
}

static int fwd[2 * MAXFWD], nfwd;

int nic_add_forward(int hostport, int guestport)
{
    if (nfwd >= MAXFWD || hostport < 0 || hostport > 65535 || guestport <= 0 || guestport > 65535) return 0;
    fwd[2 * nfwd] = hostport;
    fwd[2 * nfwd + 1] = guestport;
    nfwd++;
    return 1;
}

/* -N H:G, the same on both machines; 0 when it is not that */
int nic_forward_arg(const char *arg)
{
    int hp, gp;
    char c;
    return sscanf(arg, "%d:%d%c", &hp, &gp, &c) == 2 && nic_add_forward(hp, gp);
}

/* the ports listened on, "HOST GUEST" a line, into $TRIVM_FORWARDS once
 * all listen: with -N 0:G the host picks a free port, and a test reads
 * it here instead of guessing one that may be taken by then */
static void tell_forwards(void)
{
    char *path = getenv("TRIVM_FORWARDS"), tmp[1024];
    if (!path || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return;
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < nfwd; i++) fprintf(f, "%d %d\n", fwd[2 * i], fwd[2 * i + 1]);
    if (fclose(f) == 0) host_rename(tmp, path);
}

static void kick(Net *n, int wake)
{
    if (__atomic_exchange_n(&n->kick, 1, __ATOMIC_SEQ_CST) || !wake) return;
    if (n->notify) n->notify(n->machine);
    else host_ping(n->ready[1]);
}

/* Optional Ethernet capture, with microsecond PCAP timestamps. All I/O
 * is under the NIC lock, and capture is disabled unless requested. */
static void trace_open(Net *n)
{
    const char *path = getenv("TRIVM_NET_PCAP");
    if (!path || !*path) return;
    n->trace = fopen(path, "wb");
    if (!n->trace) { perror("trivm: TRIVM_NET_PCAP"); return; }
    uint32_t magic = 0xa1b2c3d4, header[] = {0, 0, FRAME_MAX, 1};
    uint16_t version[] = {2, 4};
    fwrite(&magic, sizeof magic, 1, n->trace);
    fwrite(version, sizeof version, 1, n->trace);
    fwrite(header, sizeof header, 1, n->trace);
    n->trace_epoch = (double)time(NULL) * 1000 - slirp_now();
}

static void trace_frame(Net *n, const uint8_t *f, int len)
{
    if (!n->trace) return;
    double ms = n->trace_epoch + slirp_now();
    uint32_t sec = (uint32_t)(ms / 1000);
    uint32_t header[] = {sec, (uint32_t)((ms - (double)sec * 1000) * 1000), (uint32_t)len, (uint32_t)len};
    fwrite(header, sizeof header, 1, n->trace);
    fwrite(f, (size_t)len, 1, n->trace);
}

static int rx_ready(Net *n)
{
    return n->qn && (!n->delay_ms || n->due[n->qh] <= slirp_now());
}

/* the gateway's output: a frame for the guest (under mu) */
static void enqueue(void *ctx, const uint8_t *f, int len)
{
    Net *n = ctx;
    if (n->qn >= RXQ || len > FRAME_MAX) return;        /* dropped */
    int t = (n->qh + n->qn) % RXQ;
    memcpy(n->q[t], f, (size_t)len);
    n->qlen[t] = len;
    if (n->delay_ms) {
        int tcp = len >= 34 && get16(f + 12) == 0x0800 && f[23] == 6;
        n->due[t] = tcp ? slirp_now() + n->delay_ms : 0;
        if (!n->qn && tcp) host_ping(n->wake[1]);
    }
    n->qn++;
    trace_frame(n, f, len);
    if (n->armed && rx_ready(n)) kick(n, 1);
}

/* kill -USR1 asks (from a signal handler: only the flag); the gateway
 * thread, awake at least once a second, writes the file */
static volatile sig_atomic_t dump_req;
void nic_dump_request(void) { dump_req = 1; }

static void dump(Net *n)
{
    char path[1024];
    const char *t = getenv("TMPDIR");
#ifdef _WIN32
    if (!t || !*t) t = getenv("TEMP");
    int pid = _getpid();
#else
    int pid = getpid();
#endif
    snprintf(path, sizeof path, "%s/trivm-%d-net.txt", t && *t ? t : "/tmp", pid);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "at %.0f ms; frames for the guest queued %d of %d, guest buffer %s, kick %d\n",
            slirp_now(), n->qn, RXQ, n->armed ? "armed" : "not armed", n->kick);
    tcp_dump(n->s, f);
    fclose(f);
    fprintf(stderr, "\n[trivm: network state in %s]\n", path);
}

static void *gw_thread(void *arg)
{
    Net *n = arg;
    struct pollfd pfd[MAXFD];
    if (n->tap >= 0) {                          /* frames from the TAP device to the guest */
        uint8_t f[FRAME_MAX];
        for (;;) {
            pfd[0].fd = n->wake[0]; pfd[0].events = POLLIN; pfd[0].revents = 0;
            pfd[1].fd = n->tap; pfd[1].events = POLLIN; pfd[1].revents = 0;
            host_poll(pfd, 2, 1000);
            if (pfd[0].revents) host_drain(n->wake[0]);
            pthread_mutex_lock(&n->mu);
            if (n->stop) { pthread_mutex_unlock(&n->mu); return NULL; }
            pthread_mutex_unlock(&n->mu);
            if (pfd[1].revents & POLLIN) {
                long len = read(n->tap, f, sizeof f);
                if (len >= 14) {
                    pthread_mutex_lock(&n->mu);
                    enqueue(n, f, (int)len);
                    pthread_mutex_unlock(&n->mu);
                }
            }
        }
    }
    for (;;) {
        int to;
        pthread_mutex_lock(&n->mu);
        if (n->stop) { pthread_mutex_unlock(&n->mu); return NULL; }
        int k = slirp_fds(n->s, pfd + 1, MAXFD - 1, &to);
        if (n->delay_ms && n->qn && n->armed) {
            double wait = n->due[n->qh] - slirp_now();
            if (wait <= 0) kick(n, 1);
            else if (wait < to) to = (int)wait + 1;
        }
        pthread_mutex_unlock(&n->mu);
        pfd[0].fd = n->wake[0];
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        host_poll(pfd, k + 1, to);
        if (pfd[0].revents) host_drain(n->wake[0]);
        pthread_mutex_lock(&n->mu);
        if (!n->stop) slirp_poll(n->s, pfd + 1, k);
        if (dump_req && !n->stop) { dump_req = 0; dump(n); }
        pthread_mutex_unlock(&n->mu);
    }
}

Net *nic_open(void *machine,
              int (*tx)(void *, uint64_t, uint8_t *, int),
              int (*rx)(void *, uint64_t, const uint8_t *, int),
              void (*wake)(void *))
{
    Net *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    n->machine = machine;
    n->tx = tx;
    n->rx = rx;
    n->notify = wake;
    if (pthread_mutex_init(&n->mu, NULL) != 0) goto free_n;
    if (!host_pair(n->wake)) goto destroy_mu;
    if (!wake && !host_pair(n->ready)) goto close_wake;
    n->q = malloc(sizeof *n->q * RXQ);
    if (!n->q) goto close_ready;
    n->tap = -1;
    trace_open(n);
    if (tapname) {
        if (nfwd) fprintf(stderr, "trivm: -N does nothing with --tap: the host forwards to the guest\n");
        if ((n->tap = tap_open()) >= 0 && pthread_create(&n->thr, NULL, gw_thread, n) == 0) return n;
        if (n->tap >= 0) close(n->tap);
        free(n->q);
        goto close_ready;
    }
    const char *delay = getenv("TRIVM_NET_DELAY_MS");
    int ms;
    char extra;
    if (delay && sscanf(delay, "%d%c", &ms, &extra) == 1 && ms > 0 && ms <= 1000) n->delay_ms = ms;
    n->s = slirp_new(enqueue, n, fwd, nfwd);
    if (n->s && pthread_create(&n->thr, NULL, gw_thread, n) == 0) { tell_forwards(); return n; }
    if (n->s) slirp_free(n->s);
    free(n->q);
close_ready:
    if (n->trace) fclose(n->trace);
    if (!wake) host_pair_close(n->ready);
close_wake:
    host_pair_close(n->wake);
destroy_mu:
    pthread_mutex_destroy(&n->mu);
free_n:
    free(n);
    return NULL;
}

void nic_close(Net *n)
{
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    n->stop = 1;
    pthread_mutex_unlock(&n->mu);
    host_ping(n->wake[1]);
    pthread_join(n->thr, NULL);
    if (n->trace) fclose(n->trace);
    if (n->s) slirp_free(n->s);
    if (n->tap >= 0) close(n->tap);
    host_pair_close(n->wake);
    if (!n->notify) host_pair_close(n->ready);
    pthread_mutex_destroy(&n->mu);
    free(n->q);
    free(n);
}

int nic_fd(Net *n) { return n && !n->notify ? n->ready[0] : -1; }

int nic_poll(Net *n)
{
    int got = 0;
    if (!n || !__atomic_load_n(&n->kick, __ATOMIC_RELAXED)) return 0;
    pthread_mutex_lock(&n->mu);
    __atomic_store_n(&n->kick, 0, __ATOMIC_SEQ_CST);
    if (!n->notify) host_drain(n->ready[0]);
    while (n->armed && rx_ready(n)) {
        const uint8_t *f = n->q[n->qh];
        int len = n->qlen[n->qh];
        n->qh = (n->qh + 1) % RXQ;
        n->qn--;
        if (n->rx(n->machine, n->rxaddr, f, len)) {
            n->rxlen = len;
            n->armed = 0;
            got = 1;
        }
    }
    pthread_mutex_unlock(&n->mu);
    return got;
}

static void transmit(Net *n, uint64_t len)
{
    uint8_t f[FRAME_MAX];
    if (len < 14 || len > FRAME_MAX || !n->tx(n->machine, n->txaddr, f, (int)len)) return;
    trace_frame(n, f, (int)len);
    if (n->tap >= 0) { if (write(n->tap, f, (size_t)len) < 0) { /* dropped, as a wire would */ } return; }
    if (slirp_input(n->s, f, (int)len)) host_ping(n->wake[1]);
}

uint64_t nic_read(Net *n, int reg)
{
    uint64_t v = 0;
    if (!n) return 0;
    pthread_mutex_lock(&n->mu);
    switch (reg) {
    case NIC_MACLO:  v = 0x123456; break;
    case NIC_MACHI:  v = 0x5254; break;
    case NIC_TXADDR: v = n->txaddr; break;
    case NIC_RXADDR: v = n->rxaddr; break;
    case NIC_RXLEN:  v = n->rxlen; break;
    case NIC_STAT:   v = 1; break;
    }
    pthread_mutex_unlock(&n->mu);
    return v;
}

void nic_write(Net *n, int reg, uint64_t v, int wake)
{
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    switch (reg) {
    case NIC_TXADDR: n->txaddr = v; break;
    case NIC_TXLEN:  transmit(n, v); break;
    case NIC_RXADDR: n->rxaddr = v; break;
    case NIC_RXCTL:
        if (v == 0) n->armed = 0;           /* the buffer is going away */
        if (v != 1) break;
        n->armed = 1;
        n->rxlen = 0;
        if (rx_ready(n)) kick(n, wake);
        else if (n->qn && n->delay_ms) host_ping(n->wake[1]);
        break;
    }
    pthread_mutex_unlock(&n->mu);
}
