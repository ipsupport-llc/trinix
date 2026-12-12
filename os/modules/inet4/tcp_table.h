/* TCP control blocks, lookup and ring storage (included by tcp.h). */
#define TCACHE 16                       /* tcbs kept for reuse once allocated */
#define TCP_INLINE 512
#define TBUF   8192                     /* send and receive buffers without window scaling */
/* A connection's rings once window scaling is agreed (window.h has the
 * option; its TCP_WS_* are the emulator gateway's). On a byte machine
 * running trinix 1 MiB each, so a 1 Gb/s path with a few milliseconds
 * of round trip is not held by the window (128 KiB let the VisionFive 2
 * over a 5 ms Wi-Fi path reach 200 Mb/s); trivm, and inet4 built on a
 * host for tests, keep 128 KiB. */
#if defined(__trinix__) && (defined(__riscv) || defined(__x86_64__))
#define INET4_WS_SHIFT 5
#define INET4_WS_BUF 1048576
#define TCP_WIDE_MAX 16                 /* connections with expanded rings: at most 32 MiB */
#else
#define INET4_WS_SHIFT TCP_WS_SHIFT
#define INET4_WS_BUF TCP_WS_BUF
#define TCP_WIDE_MAX 64                 /* at most 16 MiB for the two expanded rings */
#endif
/* A connection to this machine's own addresses (lo) has 256 KiB rings:
 * no round trip to cover, and four copies a byte through rings that
 * stay in the 2 MiB L2 (the VisionFive 2's loopback: 1 MiB rings 2.06
 * Gb/s, 256 KiB 2.61). */
#define TCP_LO_BUF (INET4_WS_BUF < 262144 ? INET4_WS_BUF : 262144)
#define TCP_WIDE_FRAMES(cap) ((2 * (cap) + PAGE - 1) / PAGE)
#define TCP_MSS 1460
#define TCP_OOO 8                       /* ranges of data received after a hole */
#define TCP_RTO 300                     /* ms, the first retransmission */
#define TCP_RTO_MAX 6000
#define TCP_RETRIES 12
#define TCP_TW_MS 2000                  /* TIME_WAIT */
#define TCP_FW2_MS 30000                /* FIN_WAIT_2 once nobody holds the socket */

#define T_FIN 1
#define T_SYN 2
#define T_RST 4
#define T_PSH 8
#define T_ACK 16

enum { CLOSED, LISTEN, SYN_SENT, SYN_RCVD, ESTAB, FIN_WAIT1, FIN_WAIT2, CLOSE_WAIT, CLOSING,
       LAST_ACK, TIME_WAIT };

static struct tcb {
    int used, state, finq;              /* finq: the user is done sending */
    int backlog, nchild, err, finrcvd;
    int rbusy, sbusy, rwait, swait;     /* a reader / writer copies without the lock; another waits */
    long wcap;                          /* each expanded ring's size (wide) */
    long gen;                           /* this connection's number (tcb_alloc, connect): a copy without
                                         * the lock finds the tcb gone to another if it changed */
    struct socket *sock;                /* 0 once closed by the user (or not yet accepted) */
    struct tcb *parent;                 /* a listener, until accept */
    long laddr, lport, raddr, rport, ttl, tos;          /* IP_TTL, IP_TOS */
    long iss, snd_una, snd_nxt, snd_max, snd_wnd, snd_wl1, snd_wl2, mss;
    long rcv_nxt, rcv_adv;
    int snd_shift, rcv_shift;
    u8 *wide;
    long rto, rtx_at, retries, until;   /* until: TIME_WAIT or FIN_WAIT_2 ends */
    /* SO_KEEPALIVE: after ka_idle s with nothing from the peer, a probe
     * every ka_intvl s; ka_cnt unanswered drop the connection */
    int keepalive, ka_probes, nodelay;
    long ka_idle, ka_intvl, ka_cnt, last_rx;
    long mss_cap;                       /* TCP_MAXSEG set by the user: 0 none */
    long shead, slen, rhead, rlen;      /* the rings: sbuf from snd_una on, rbuf unread */
    long ooo[TCP_OOO + 1][2];           /* data after a hole, in rbuf: [start, end) sequence numbers */
    int nooo, dupacks;
    int ackpend;                        /* in-order segments since the last ACK we sent */
    struct tcb *hash_next;
    struct tcb *pending, **prev_pending;
    int wakepend;                       /* data or room for the socket: tcp_flush wakes it */
    int txblocked;                      /* the device refused a segment (queue full): retry */
    int finooo;                         /* a FIN came after a hole, at finseq */
    long finseq, last_win;              /* last_win: the window field of the last ACK */
    long cwnd, ssthresh, cabytes;       /* congestion control (above); cwnd 0: not started yet */
    long recover;                       /* fast recovery lasts until this is acknowledged */
    int inrec;
    /* Two 8 KiB rings would cost 64 MiB for 2000 loopback pairs.
     * Short transfers fit in the control block's own frame. */
    u8 *send_ring, *recv_ring;
    u8 sbuf[TCP_INLINE], rbuf[TCP_INLINE];
};
/* The connections: a directory (frames, mod_init) of TCP_MAX_CONNS_CAP
 * pointers, each tcb in frames of its own, taken when needed up to
 * net.inet4.tcp.max_conns (tcp_max_conns, the kernel's) and kept in
 * tcp_conns. A tcb is never moved; one freed beyond the first TCACHE
 * gives its frames back on the next tick. ntcb: slots ever used. */
static struct tcb **tcbs;

/* The directory ends with buckets for incoming segments. A listener
 * has remote port zero. Most packets find an exact match first. */
#define TCP_BUCKETS 1024
static struct tcb **tcp_bucket(long local, long remote)
{
    return &tcbs[TCP_MAX_CONNS_CAP + (local + remote * 31) % TCP_BUCKETS];
}

static void tcp_unlink(struct tcb *t)
{
    struct tcb **p = tcp_bucket(t->lport, t->rport);
    while (*p && *p != t) p = &(*p)->hash_next;
    if (*p) *p = t->hash_next;
}

static void tcp_link(struct tcb *t)
{
    struct tcb **p = tcp_bucket(t->lport, t->rport);
    t->hash_next = *p;
    *p = t;
}

/* A socket call flushes even when all other sockets are idle. Queue
 * only the endpoints with ACKs or wakeups, once each until flushed. */
static struct tcb *pending_tcp;

static void tcp_defer(struct tcb *t)
{
    t->wakepend = 1;
    if (t->prev_pending) return;
    t->pending = pending_tcp;
    if (pending_tcp) pending_tcp->prev_pending = &t->pending;
    t->prev_pending = &pending_tcp;
    pending_tcp = t;
}

static void tcp_cancel(struct tcb *t)
{
    if (!t->prev_pending) return;
    *t->prev_pending = t->pending;
    if (t->pending) t->pending->prev_pending = t->prev_pending;
    t->prev_pending = 0;
}

static long ntcb, nwide, tcp_gens;
#define TCB_FRAMES ((long)((sizeof(struct tcb) + PAGE - 1) / PAGE))
static long next_tcp = 49152;

static long seqadd(long a, long n) { return (a + n) % M32; }
static long seqdiff(long a, long b)              /* a - b, as -2^31 .. 2^31 */
{
    long d = (a - b) % M32;
    if (d < 0) d += M32;
    return d >= M32 / 2 ? d - M32 : d;
}

static struct tcb *tcb(struct socket *s) { return (struct tcb *)s->pcb; }

/* tcb i if it is in use, else 0 */
static struct tcb *tcb_at(long i) { return tcbs[i] && tcbs[i]->used ? tcbs[i] : 0; }

static struct tcb *tcb_alloc(void)
{
    struct tcb *t = 0;
    if (tcp_conns >= tcp_max_conns) return 0;
    for (long i = 0; i < ntcb && !t; i++) if (tcbs[i] && !tcbs[i]->used) t = tcbs[i];
    for (long i = 0; i < TCP_MAX_CONNS_CAP && !t; i++)
        if (!tcbs[i]) {
            if (!(tcbs[i] = (struct tcb *)frames_alloc((int)TCB_FRAMES))) return 0;
            t = tcbs[i];
            if (i >= ntcb) ntcb = i + 1;
        }
    if (!t) return 0;
    kmemset((char *)t, 0, sizeof(struct tcb) - sizeof t->sbuf - sizeof t->rbuf);
    t->gen = ++tcp_gens;
    t->used = 1;
    t->mss = 536;
    t->ttl = 64;
    t->tos = 0;
    t->ka_idle = 7200;                  /* Linux's defaults */
    t->ka_intvl = 75;
    t->ka_cnt = 9;
    t->last_rx = clock_ms();
    t->rto = TCP_RTO;
    tcp_conns++;
    return t;
}

/* Reserve both rings before offering the option. The offer stays on
 * retransmitted SYNs; a peer that omits the option frees the space. */
static void tcp_widen(struct tcb *t)
{
    if (nwide >= TCP_WIDE_MAX) return;
    long cap = is_local(t->raddr) ? TCP_LO_BUF : INET4_WS_BUF;
    t->wide = (u8 *)frames_alloc(TCP_WIDE_FRAMES(cap));
    if (t->wide) { nwide++; t->wcap = cap; }
}

static void tcp_unwiden(struct tcb *t)
{
    if (!t->wide) return;
    frames_release(t->wide, TCP_WIDE_FRAMES(t->wcap));
    t->wide = 0;
    nwide--;
}

static long tcp_bufsize(struct tcb *t) { return t->wide ? t->wcap : TBUF; }

/* Room enough to wake a writer or answer poll's POLLOUT: a third of the
 * send ring, as Linux's sk_stream_wspace rule. With "any room", iperf3
 * on the VisionFive 2 woke at every ACK and wrote a few KiB each time:
 * its hart was busy all the time with system calls, not with sending. */
static int tcp_wspace(struct tcb *t) { return tcp_bufsize(t) - t->slen >= tcp_bufsize(t) / 3; }
#define RING_FRAMES ((TBUF + PAGE - 1) / PAGE)

/* Keep the advertised window and offsets. Grow before a write would
 * cross the inline prefix, including a write after a hole. */
static int ring_room(u8 **ring, u8 *prefix)
{
    if (*ring) return 1;
    *ring = (u8 *)frames_alloc(RING_FRAMES);
    if (!*ring) return 0;
    kmemcpy((char *)*ring, (char *)prefix, TCP_INLINE);
    return 1;
}

static void ring_free(u8 **ring)
{
    if (*ring) frames_release(*ring, RING_FRAMES);
    *ring = 0;
}

static u8 *tcp_sbuf(struct tcb *t)
{
    if (t->wide) return t->wide;
    return t->send_ring ? t->send_ring : t->sbuf;
}

static u8 *tcp_rbuf(struct tcb *t)
{
    if (t->wide) return t->wide + t->wcap;
    return t->recv_ring ? t->recv_ring : t->rbuf;
}

static void ring_write(u8 *ring, long cap, long at, u8 *data, long n)
{
    long k = n < cap - at ? n : cap - at;
    kmemcpy(ring + at, data, k);
    if (k < n) kmemcpy(ring, data + k, n - k);
}

static void ring_read(u8 *data, u8 *ring, long cap, long at, long n)
{
    long k = n < cap - at ? n : cap - at;
    kmemcpy(data, ring + at, k);
    if (k < n) kmemcpy(data + k, ring, n - k);
}

static void tcb_free(struct tcb *t)
{
    tcp_unlink(t);
    tcp_cancel(t);
    t->ackpend = t->wakepend = 0;
    if (t->sock) { t->sock->pcb = 0; sock_wakeup(t->sock); }
    ring_free(&t->send_ring);
    ring_free(&t->recv_ring);
    if (t->used) tcp_conns--;
    tcp_unwiden(t);
    t->used = 0;
    t->state = CLOSED;
}

/* the frames of every tcb (mod_exit), or of the unused ones beyond TCACHE */
static void tcbs_release(long from)
{
    for (long i = from; tcbs && i < ntcb; i++)
        if (tcbs[i] && (from == 0 || !tcbs[i]->used)) {
            ring_free(&tcbs[i]->send_ring);
            ring_free(&tcbs[i]->recv_ring);
            tcp_unwiden(tcbs[i]);
            frames_release(tcbs[i], TCB_FRAMES);
            tcbs[i] = 0;
        }
}

/* the port taken for a bind: by any socket on it but one in TIME_WAIT;
 * with reuse (the binding socket's SO_REUSEADDR, as BSD has it) only by
 * one that listens or is bound and not yet connected, so a server can
 * listen again while connections it accepted on the port live on */
static int tcp_port_used(long port, int reuse)
{
    for (long i = 0; i < ntcb; i++) {
        struct tcb *x = tcb_at(i);
        if (!x || x->lport != port || x->state == TIME_WAIT) continue;
        if (reuse && x->state != LISTEN && x->state != CLOSED) continue;
        return 1;
    }
    return 0;
}
