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
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#endif
#ifdef __linux__
#include <sys/ioctl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#endif

#define RXQ     256               /* frames waiting for an armed buffer */
#define MAXFD   1024
#define MAXFWD  64

#define MAXPEER 16

enum { CARD_GATEWAY, CARD_TAP, CARD_LINK };

/* one Ethernet card: its registers, the frames waiting for the guest,
 * and what is on the other end of its cable */
typedef struct Card {
    struct Net *n;
    int      kind;
    Slirp   *s;                   /* CARD_GATEWAY: the user-mode gateway */
    int      fd;                  /* CARD_TAP: the TAP device; CARD_LINK: our socket; else -1 */
    uint8_t  mac[6];
    uint64_t txaddr, rxaddr;
    int      rxlen;
    int      armed;
    uint8_t (*q)[FRAME_MAX];
    int      qlen[RXQ], qh, qn;
    double   due[RXQ];
    int      delay_ms;
    FILE    *trace;
    char     dir[256], self[300]; /* CARD_LINK: the hub directory, our socket in it */
    char     peer[MAXPEER][300];
    int      npeer;
    double   peers_at;            /* when the peer list was read */
} Card;

struct Net {
    void    *machine;
    int    (*tx)(void *, uint64_t, uint8_t *, int);
    int    (*rx)(void *, uint64_t, const uint8_t *, int);
    void   (*notify)(void *);
    int      ready[2];            /* a wake pair: NIC input wakes the RV64 WFI poll */
    pthread_mutex_t mu;
    pthread_t thr;
    int      stop, wake[2];       /* a wake pair: the gateway thread's poll */
    double   trace_epoch;
    int      kick;                /* atomic: the guest CPU has something to look at */
    Card     card[NIC_MAX];
    int      ncard;
};

/* what the command line asked for, card by card: -n, -N or --tap make
 * card 0 the gateway or the TAP device; each --link adds a card */
static int want_gateway;
static const char *linkdir[NIC_MAX];
static int nlink;

void nic_gateway_arg(void) { want_gateway = 1; }

int nic_link_arg(const char *dir)
{
#ifdef _WIN32
    (void)dir;
    return 0;
#else
    if (nlink >= NIC_MAX - 1 || strlen(dir) > 200) return 0;
    linkdir[nlink++] = dir;
    return 1;
#endif
}

int nic_reg(int reg, int *card)
{
    if (reg < NIC_MACLO) return 0;
    int k = (reg - NIC_MACLO) / NIC_STRIDE, r = reg - k * NIC_STRIDE;
    if (k >= NIC_MAX || r > NIC_STAT) return 0;
    if (card) *card = k;
    return r;
}

/* --tap NAME: the NIC's frames go to and come from the Linux TAP device
 * NAME instead of the user-mode gateway (slirp); the host does the rest
 * (an address on it, routing, NAT: release/vm/provision.sh) */
static const char *tapname;

int nic_tap_arg(const char *name)
{
#ifdef __linux__
    tapname = name;
    want_gateway = 1;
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
    if (sscanf(arg, "%d:%d%c", &hp, &gp, &c) != 2 || !nic_add_forward(hp, gp)) return 0;
    want_gateway = 1;
    return 1;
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

/* Optional Ethernet capture, with microsecond PCAP timestamps: card 0
 * into $TRIVM_NET_PCAP, card k into $TRIVM_NET_PCAP.k. All I/O is under
 * the NIC lock, and capture is disabled unless requested. */
static void trace_open(Card *c, int k)
{
    const char *path = getenv("TRIVM_NET_PCAP");
    char name[1100];
    if (!path || !*path) return;
    if (k) snprintf(name, sizeof name, "%s.%d", path, k);
    else snprintf(name, sizeof name, "%s", path);
    c->trace = fopen(name, "wb");
    if (!c->trace) { perror("trivm: TRIVM_NET_PCAP"); return; }
    uint32_t magic = 0xa1b2c3d4, header[] = {0, 0, FRAME_MAX, 1};
    uint16_t version[] = {2, 4};
    fwrite(&magic, sizeof magic, 1, c->trace);
    fwrite(version, sizeof version, 1, c->trace);
    fwrite(header, sizeof header, 1, c->trace);
}

static void trace_frame(Card *c, const uint8_t *f, int len)
{
    if (!c->trace) return;
    double ms = c->n->trace_epoch + slirp_now();
    uint32_t sec = (uint32_t)(ms / 1000);
    uint32_t header[] = {sec, (uint32_t)((ms - (double)sec * 1000) * 1000), (uint32_t)len, (uint32_t)len};
    fwrite(header, sizeof header, 1, c->trace);
    fwrite(f, (size_t)len, 1, c->trace);
}

static int rx_ready(Card *c)
{
    return c->qn && (!c->delay_ms || c->due[c->qh] <= slirp_now());
}

/* a frame for the guest on card c (under mu): from the gateway, the TAP
 * device or the link */
static void enqueue(void *ctx, const uint8_t *f, int len)
{
    Card *c = ctx;
    if (c->qn >= RXQ || len > FRAME_MAX) return;        /* dropped */
    int t = (c->qh + c->qn) % RXQ;
    memcpy(c->q[t], f, (size_t)len);
    c->qlen[t] = len;
    if (c->delay_ms) {
        int tcp = len >= 34 && get16(f + 12) == 0x0800 && f[23] == 6;
        c->due[t] = tcp ? slirp_now() + c->delay_ms : 0;
        if (!c->qn && tcp) host_ping(c->n->wake[1]);
    }
    c->qn++;
    trace_frame(c, f, len);
    if (c->armed && rx_ready(c)) kick(c->n, 1);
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
    for (int k = 0; k < n->ncard; k++) {
        Card *c = &n->card[k];
        fprintf(f, "card %d at %.0f ms; frames for the guest queued %d of %d, guest buffer %s, kick %d\n",
                k, slirp_now(), c->qn, RXQ, c->armed ? "armed" : "not armed", n->kick);
        if (c->s) tcp_dump(c->s, f);
    }
    fclose(f);
    fprintf(stderr, "\n[trivm: network state in %s]\n", path);
}

#ifndef _WIN32
/* --link DIR: a hub. Each card on it binds a datagram socket DIR/PID-K
 * and sends every frame to the other sockets there, read again at most
 * once a second; a socket nobody reads is a cable to nowhere */
static void link_peers(Card *c)
{
    double now = slirp_now();
    if (c->npeer && now - c->peers_at < 1000) return;
    c->peers_at = now;
    c->npeer = 0;
    DIR *d = opendir(c->dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && c->npeer < MAXPEER) {
        if (e->d_name[0] == '.') continue;
        snprintf(c->peer[c->npeer], sizeof c->peer[0], "%s/%s", c->dir, e->d_name);
        if (strcmp(c->peer[c->npeer], c->self)) c->npeer++;
    }
    closedir(d);
}

static void link_send(Card *c, const uint8_t *f, int len)
{
    link_peers(c);
    for (int i = 0; i < c->npeer; i++) {
        struct sockaddr_un a;
        memset(&a, 0, sizeof a);
        a.sun_family = AF_UNIX;
        snprintf(a.sun_path, sizeof a.sun_path, "%s", c->peer[i]);
        if (sendto(c->fd, f, (size_t)len, 0, (struct sockaddr *)&a, sizeof a) < 0
            && (errno == ECONNREFUSED || errno == ENOENT))
            c->peers_at = 0;                    /* gone: read the hub again next time */
        /* a full receiver drops the frame, as a busy wire would */
    }
}

static int link_open(Card *c, const char *dir, int k)
{
    struct sockaddr_un a;
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0), big = 1 << 20;
    if (fd < 0) { perror("trivm: --link socket"); return 0; }
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    snprintf(c->self, sizeof c->self, "%s/%d-%d", dir, (int)getpid(), k);
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (strlen(c->self) >= sizeof a.sun_path) {
        fprintf(stderr, "trivm: --link %s: the path is too long for a socket\n", dir);
        close(fd);
        return 0;
    }
    snprintf(a.sun_path, sizeof a.sun_path, "%s", c->self);
    unlink(c->self);                            /* our own, left by a run before a reboot */
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        fprintf(stderr, "trivm: --link %s: %s\n", dir, strerror(errno));
        close(fd);
        return 0;
    }
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    c->fd = fd;
    return 1;
}
#endif

static void card_close(Card *c)
{
    if (c->trace) fclose(c->trace);
    if (c->s) slirp_free(c->s);
    if (c->fd >= 0) {
        close(c->fd);
#ifndef _WIN32
        if (c->kind == CARD_LINK) unlink(c->self);
#endif
    }
    free(c->q);
}

/* frames from a TAP device or a link into the card's queue */
static void card_read(Net *n, Card *c)
{
    uint8_t f[FRAME_MAX];
    for (;;) {
#ifdef _WIN32
        long len = -1;
#else
        long len = c->kind == CARD_LINK ? recv(c->fd, f, sizeof f, 0) : read(c->fd, f, sizeof f);
#endif
        if (len < 14) return;
        pthread_mutex_lock(&n->mu);
        enqueue(c, f, (int)len);
        pthread_mutex_unlock(&n->mu);
        if (c->kind != CARD_LINK) return;       /* the TAP fd blocks: one a wakeup */
    }
}

static void *gw_thread(void *arg)
{
    Net *n = arg;
    struct pollfd pfd[MAXFD];
    for (;;) {
        int to = 1000, k = 1, cardfd[NIC_MAX];
        pthread_mutex_lock(&n->mu);
        if (n->stop) { pthread_mutex_unlock(&n->mu); return NULL; }
        for (int i = 0; i < n->ncard; i++) {
            Card *c = &n->card[i];
            cardfd[i] = -1;
            if (c->fd >= 0) {
                cardfd[i] = k;
                pfd[k].fd = c->fd; pfd[k].events = POLLIN; pfd[k].revents = 0;
                k++;
            }
        }
        int gw = k, ngw = 0;
        Card *g = n->card[0].s ? &n->card[0] : NULL;
        if (g) {
            ngw = slirp_fds(g->s, pfd + gw, MAXFD - gw, &to);
            if (g->delay_ms && g->qn && g->armed) {
                double wait = g->due[g->qh] - slirp_now();
                if (wait <= 0) kick(n, 1);
                else if (wait < to) to = (int)wait + 1;
            }
        }
        pthread_mutex_unlock(&n->mu);
        pfd[0].fd = n->wake[0];
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        host_poll(pfd, gw + ngw, to);
        if (pfd[0].revents) host_drain(n->wake[0]);
        for (int i = 0; i < n->ncard; i++)
            if (cardfd[i] >= 0 && (pfd[cardfd[i]].revents & POLLIN)) card_read(n, &n->card[i]);
        pthread_mutex_lock(&n->mu);
        if (g && !n->stop) slirp_poll(g->s, pfd + gw, ngw);
        if (dump_req && !n->stop) { dump_req = 0; dump(n); }
        pthread_mutex_unlock(&n->mu);
    }
}

static int card_open(Net *n, int k, int kind, const char *dir)
{
    Card *c = &n->card[k];
    c->n = n;
    c->kind = kind;
    c->fd = -1;
    c->q = malloc(sizeof *c->q * RXQ);
    if (!c->q) return 0;
    trace_open(c, k);
    static const uint8_t mac0[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
    memcpy(c->mac, mac0, 6);
    if (kind == CARD_TAP) {
        if (nfwd) fprintf(stderr, "trivm: -N does nothing with --tap: the host forwards to the guest\n");
        return (c->fd = tap_open()) >= 0;
    }
    if (kind == CARD_GATEWAY) {
        const char *delay = getenv("TRIVM_NET_DELAY_MS");
        int ms;
        char extra;
        if (delay && sscanf(delay, "%d%c", &ms, &extra) == 1 && ms > 0 && ms <= 1000) c->delay_ms = ms;
        return (c->s = slirp_new(enqueue, c, fwd, nfwd)) != NULL;
    }
#ifdef _WIN32
    (void)dir;
    return 0;
#else
    /* a link card's MAC is the host's process and the card: unique on
     * any hub this host's emulators share, the same across a reboot */
    int pid = (int)getpid();
    c->mac[1] = 0x55;
    c->mac[2] = (uint8_t)(pid >> 16);
    c->mac[3] = (uint8_t)(pid >> 8);
    c->mac[4] = (uint8_t)pid;
    c->mac[5] = (uint8_t)k;
    return link_open(c, dir, k);
#endif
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
    n->trace_epoch = (double)time(NULL) * 1000 - slirp_now();
    if (pthread_mutex_init(&n->mu, NULL) != 0) goto free_n;
    if (!host_pair(n->wake)) goto destroy_mu;
    if (!wake && !host_pair(n->ready)) goto close_wake;
    if (want_gateway && !card_open(n, n->ncard++, tapname ? CARD_TAP : CARD_GATEWAY, NULL)) goto close_cards;
    for (int i = 0; i < nlink; i++)
        if (!card_open(n, n->ncard++, CARD_LINK, linkdir[i])) goto close_cards;
    if (pthread_create(&n->thr, NULL, gw_thread, n) == 0) {
        if (n->card[0].s) tell_forwards();
        return n;
    }
close_cards:
    for (int i = 0; i < n->ncard; i++) card_close(&n->card[i]);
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
    for (int i = 0; i < n->ncard; i++) card_close(&n->card[i]);
    host_pair_close(n->wake);
    if (!n->notify) host_pair_close(n->ready);
    pthread_mutex_destroy(&n->mu);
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
    for (int k = 0; k < n->ncard; k++) {
        Card *c = &n->card[k];
        while (c->armed && rx_ready(c)) {
            const uint8_t *f = c->q[c->qh];
            int len = c->qlen[c->qh];
            c->qh = (c->qh + 1) % RXQ;
            c->qn--;
            if (n->rx(n->machine, c->rxaddr, f, len)) {
                c->rxlen = len;
                c->armed = 0;
                got = 1;
            }
        }
    }
    pthread_mutex_unlock(&n->mu);
    return got;
}

static void transmit(Card *c, uint64_t len)
{
    Net *n = c->n;
    uint8_t f[FRAME_MAX];
    if (len < 14 || len > FRAME_MAX || !n->tx(n->machine, c->txaddr, f, (int)len)) return;
    trace_frame(c, f, (int)len);
    if (c->kind == CARD_TAP) { if (write(c->fd, f, (size_t)len) < 0) { /* dropped, as a wire would */ } return; }
#ifndef _WIN32
    if (c->kind == CARD_LINK) { link_send(c, f, (int)len); return; }
#endif
    if (slirp_input(c->s, f, (int)len)) host_ping(n->wake[1]);
}

uint64_t nic_read(Net *n, int reg)
{
    uint64_t v = 0;
    int k, r = nic_reg(reg, &k);
    if (!n || !r || k >= n->ncard) return 0;
    Card *c = &n->card[k];
    pthread_mutex_lock(&n->mu);
    switch (r) {
    case NIC_MACLO:  v = (uint64_t)c->mac[2] << 24 | (uint64_t)c->mac[3] << 16 | c->mac[4] << 8 | c->mac[5]; break;
    case NIC_MACHI:  v = (uint64_t)c->mac[0] << 8 | c->mac[1]; break;
    case NIC_TXADDR: v = c->txaddr; break;
    case NIC_RXADDR: v = c->rxaddr; break;
    case NIC_RXLEN:  v = (uint64_t)c->rxlen; break;
    case NIC_STAT:   v = 1; break;
    }
    pthread_mutex_unlock(&n->mu);
    return v;
}

void nic_write(Net *n, int reg, uint64_t v, int wake)
{
    int k, r = nic_reg(reg, &k);
    if (!n || !r || k >= n->ncard) return;
    Card *c = &n->card[k];
    pthread_mutex_lock(&n->mu);
    switch (r) {
    case NIC_TXADDR: c->txaddr = v; break;
    case NIC_TXLEN:  transmit(c, v); break;
    case NIC_RXADDR: c->rxaddr = v; break;
    case NIC_RXCTL:
        if (v == 0) c->armed = 0;           /* the buffer is going away */
        if (v != 1) break;
        c->armed = 1;
        c->rxlen = 0;
        if (rx_ready(c)) kick(n, wake);
        else if (c->qn && c->delay_ms) host_ping(n->wake[1]);
        break;
    }
    pthread_mutex_unlock(&n->mu);
}
