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
    long wcap;                          /* each expanded ring's size (wide) */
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
    struct tcb *hash_next, *bind_next;
    long bound;                         /* negative when SO_REUSEADDR may bind */
    long slot;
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
/* A stable slot outlives its tcb. owner is zero when free, -1
 * during allocation, otherwise the address of a permanent lock.
 * A listener owns all its unaccepted children. Accept and close
 * publish the new owner as their last access under the old one.
 * A stale lookup must never follow the tcb pointer before checking
 * ownership again. */
static struct tcp_slot {
    long owner, orphan, due;
    struct tcb *t;
} *slots;
static long ntcb, nwide;
#define TCB_FRAMES ((long)((sizeof(struct tcb) + PAGE - 1) / PAGE))
static long next_tcp = 49152;
#define TCP_BUCKETS 1024
static struct tcb *buckets[TCP_BUCKETS], *bindings[TCP_BUCKETS];
static long stripes[128];

static long count_slots(void) { return arch_cas(&ntcb, 0, 0); }
static long owner_of(long i) { return arch_cas(&slots[i].owner, 0, 0); }

static long *lock_slot(long i)
{
    for (;;) {
        long a = owner_of(i);
        if (!a || a == -1) return 0;
        net_take((long *)a, NET_SOCKET);
        if (a == owner_of(i)) return (long *)a;
        net_drop((long *)a);
    }
}

/* Only the owner writes due. A tick can skip an idle connection
 * without following a pointer into memory which may have gone away.
 * An old deadline (a packet restarted keepalive) only means an
 * extra check under the lock. */
static void tcp_schedule(struct tcb *t)
{
    long due = t->rtx_at;
    if (t->until && (!due || t->until < due)) due = t->until;
    if (!due && t->keepalive && (t->state == ESTAB || t->state == CLOSE_WAIT))
        due = t->last_rx + (t->ka_idle + t->ka_probes * t->ka_intvl) * 1000;
    if (t->txblocked) due = 1;
    long *p = &slots[t->slot].due;
    arch_cas(p, arch_cas(p, 0, 0), due);
}

static void tcp_expiry(struct tcb *t, long delay)
{
    t->until = clock_ms() + delay;
    tcp_schedule(t);
}

static void tcp_publish(struct tcb *t, long *lock)
{
    long *p = &slots[t->slot].owner;
    arch_cas(p, owner_of(t->slot), (long)lock);
}

/* Local port reservations have their own chain under the same
 * stripe as a listener. A connection can change its reuse status
 * without leaving the chain. The local port stays fixed until free. */
static int port_locked(long port, int reuse)
{
    for (struct tcb *t = bindings[port % TCP_BUCKETS]; t; t = t->bind_next)
        if (t->bound == port || (!reuse && t->bound == -port)) return 1;
    return 0;
}

static void bind_link(struct tcb *t, long port)
{
    int b = t->lport % TCP_BUCKETS;
    t->bind_next = bindings[b];
    bindings[b] = t;
    t->bound = port;
}

static void tcp_port(struct tcb *t, long port)
{
    if (t->bound == port) return;
    int b = t->lport % TCP_BUCKETS;
    net_take(&stripes[b % 128], NET_INDEX);
    if (!t->bound) bind_link(t, port);
    else if (port) t->bound = port;
    else {
        struct tcb **p = &bindings[b];
        while (*p && *p != t) p = &(*p)->bind_next;
        if (*p) *p = t->bind_next;
        t->bound = 0;
    }
    net_drop(&stripes[b % 128]);
}

static int bucket(long local, long remote)
{
    return (local + remote * 31) % TCP_BUCKETS;
}

static void tcp_unlink(struct tcb *t)
{
    int b = bucket(t->lport, t->rport);
    net_take(&stripes[b % 128], NET_INDEX);
    struct tcb **p = &buckets[b];
    while (*p && *p != t) p = &(*p)->hash_next;
    if (*p) *p = t->hash_next;
    net_drop(&stripes[b % 128]);
}

static void tcp_link(struct tcb *t)
{
    int b = bucket(t->lport, t->rport);
    net_take(&stripes[b % 128], NET_INDEX);
    t->hash_next = buckets[b];
    buckets[b] = t;
    net_drop(&stripes[b % 128]);
}

/* Keys are immutable from link through unlink. A lookup copies only
 * the slot number under the stripe, never a pointer into the chain. */
static long tcp_find(long dst, long local, long src, long remote)
{
    int b = bucket(local, remote);
    long index = -1;
    net_take(&stripes[b % 128], NET_INDEX);
    for (struct tcb *t = buckets[b]; t; t = t->hash_next)
        if (t->lport == local && t->rport == remote &&
            (remote ? t->laddr == dst && t->raddr == src : !t->laddr || t->laddr == dst)) {
            index = t->slot;
            break;
        }
    net_drop(&stripes[b % 128]);
    return index;
}

/* Per-hart delayed ACKs. If the queue fills, ACK the segment now.
 * A stale entry can at most flush a later batch's ACK early. */
#define ACK_BATCH 128
static struct ack_queue { int n; long slot[ACK_BATCH]; } acks[NCPU];

static void tcp_defer(struct tcb *t)
{
    if (t->sock) sock_wakeup(t->sock);
    struct ack_queue *q = &acks[arch_hartid()];
    if (!t->wakepend && q->n < ACK_BATCH) {
        t->wakepend = 1;
        q->slot[q->n++] = t->slot;
    }
}

static long seqadd(long a, long n) { return (a + n) % M32; }
static long seqdiff(long a, long b)              /* a - b, as -2^31 .. 2^31 */
{
    long d = (a - b) % M32;
    if (d < 0) d += M32;
    return d >= M32 / 2 ? d - M32 : d;
}

static struct tcb *tcb(struct socket *s) { return (struct tcb *)s->pcb; }

/* Only under the configuration writer (netstat and module removal). */
static struct tcb *tcb_at(long i) { return owner_of(i) ? slots[i].t : 0; }

static struct tcb *tcb_alloc(void)
{
    if (net_add(&tcp_conns, 1) > tcp_max_conns) {
        net_add(&tcp_conns, -1);
        return 0;
    }
    long i;
    for (i = 0; i < TCP_MAX_CONNS_CAP; i++)
        if (!slots[i].owner && !arch_cas(&slots[i].owner, 0, -1)) break;
    if (i == TCP_MAX_CONNS_CAP) { net_add(&tcp_conns, -1); return 0; }
    struct tcb *t = slots[i].t;
    if (!t) t = (struct tcb *)frames_alloc((int)TCB_FRAMES);
    if (!t) {
        arch_cas(&slots[i].owner, -1, 0);
        net_add(&tcp_conns, -1);
        return 0;
    }
    slots[i].t = t;
    long n;
    while ((n = count_slots()) <= i && arch_cas(&ntcb, n, i + 1) != n) ;
    kmemset((char *)t, 0, sizeof(struct tcb) - sizeof t->sbuf - sizeof t->rbuf);
    t->slot = i;
    t->used = 1;
    t->mss = 536;
    t->ttl = 64;
    t->tos = 0;
    t->ka_idle = 7200;                  /* Linux's defaults */
    t->ka_intvl = 75;
    t->ka_cnt = 9;
    t->last_rx = clock_ms();
    t->rto = TCP_RTO;
    return t;
}

/* Reserve both rings before offering the option. The offer stays on
 * retransmitted SYNs; a peer that omits the option frees the space. */
static void tcp_widen(struct tcb *t)
{
    if (net_add(&nwide, 1) > TCP_WIDE_MAX) { net_add(&nwide, -1); return; }
    long cap = is_local(t->raddr) ? TCP_LO_BUF : INET4_WS_BUF;
    t->wide = (u8 *)frames_alloc(TCP_WIDE_FRAMES(cap));
    if (t->wide) t->wcap = cap;
    else net_add(&nwide, -1);
}

static void tcp_unwiden(struct tcb *t)
{
    if (!t->wide) return;
    frames_release(t->wide, TCP_WIDE_FRAMES(t->wcap));
    t->wide = 0;
    net_add(&nwide, -1);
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
    tcp_port(t, 0);
    t->ackpend = t->wakepend = 0;
    if (t->sock) { t->sock->pcb = 0; sock_wakeup(t->sock); }
    ring_free(&t->send_ring);
    ring_free(&t->recv_ring);
    tcp_unwiden(t);
    long i = t->slot;
    arch_cas(&slots[i].due, arch_cas(&slots[i].due, 0, 0), 0);
    if (i >= TCACHE) {
        slots[i].t = 0;
        frames_release(t, TCB_FRAMES);
    }
    arch_cas(&slots[i].owner, owner_of(i), 0);
    net_add(&tcp_conns, -1);
}
