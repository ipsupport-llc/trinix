/* inet4/tcp.h - TCP (part of inet4.c, included there).
 *
 * RFC 793 states, MSS and window scale options, NewReno congestion
 * control (below), no SACK. A segment
 * that arrives after a hole goes into the receive ring where it
 * belongs and its range is noted (up to TCP_OOO ranges); the hole is
 * acknowledged at once, and when it fills, rcv_nxt moves over all that
 * joins it. Three duplicate acknowledgements send the oldest
 * unacknowledged segment again at once (fast retransmit). A
 * retransmission timeout goes back to the oldest unacknowledged byte
 * and sends everything again from there, doubling the timeout each
 * time; after TCP_RETRIES the connection is dropped.
 *
 * In-order data is acknowledged every second segment and at the end of
 * the batch of frames a driver handed over (net_rx_done, in_flush), so
 * a delayed acknowledgement never waits for a timer; a segment after a
 * hole, one that fills it, a FIN and a duplicate are acknowledged at
 * once.
 *
 * Congestion control is NewReno (RFC 5681, 6582): what is in flight
 * stays under the smaller of the peer's window and cwnd. cwnd starts at
 * ten segments (RFC 6928) and grows by what each ACK acknowledges (slow
 * start, at most two segments an ACK, RFC 3465) up to ssthresh, then by
 * a segment a window's worth of ACKs. Three duplicate ACKs halve it and
 * resend the oldest segment (fast retransmit); until all that was out
 * then is acknowledged, each partial ACK resends the next hole at once
 * (fast recovery), so a burst of losses costs a round trip a segment, not
 * a timeout. A timeout starts again from one segment. Before, the peer's
 * window was the only limit: toward a Linux server (megabytes of window)
 * the VisionFive 2 sent it all at once, the switch dropped a run of it,
 * and every loss after the first waited for a timeout that doubled up to
 * seconds (iperf3 toward the server: 353 Mbit/s, stalls of 8 s). lo
 * loses nothing and is not limited.
 *
 * Sequence numbers are taken mod 2^32 and compared with seqdiff.
 */

#include "window.h"

#define TCACHE 16                       /* tcbs kept for reuse once allocated */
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
    int wakepend;                       /* data or room for the socket: tcp_flush wakes it */
    int txblocked;                      /* the device refused a segment (queue full): retry */
    int finooo;                         /* a FIN came after a hole, at finseq */
    long finseq, last_win;              /* last_win: the window field of the last ACK */
    long cwnd, ssthresh, cabytes;       /* congestion control (above); cwnd 0: not started yet */
    long recover;                       /* fast recovery lasts until this is acknowledged */
    int inrec;
    u8 sbuf[TBUF], rbuf[TBUF];
};
/* The connections: a directory (frames, mod_init) of TCP_MAX_CONNS_CAP
 * pointers, each tcb in frames of its own, taken when needed up to
 * net.inet4.tcp.max_conns (tcp_max_conns, the kernel's) and kept in
 * tcp_conns. A tcb is never moved; one freed beyond the first TCACHE
 * gives its frames back on the next tick. ntcb: slots ever used. */
static struct tcb **tcbs;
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
    kmemset((char *)t, 0, sizeof(struct tcb) - 2 * TBUF);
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
static u8 *tcp_sbuf(struct tcb *t) { return t->wide ? t->wide : t->sbuf; }
static u8 *tcp_rbuf(struct tcb *t) { return t->wide ? t->wide + t->wcap : t->rbuf; }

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
    t->ackpend = t->wakepend = 0;
    if (t->sock) { t->sock->pcb = 0; sock_wakeup(t->sock); }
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

/* the largest segment toward raddr: the MTU of the interface its route
 * leaves by, less the IP and TCP headers (TCP_MSS on Ethernet; 32 KiB
 * less 40 over lo on a byte machine), and never more than IP sends
 * (IP4_MAX): a larger one would be refused every time it went out */
static long tcp_lmss(long raddr)
{
    long hop;
    int i = route(raddr, &hop);
    long m = i > 0 ? ip_mtu(i) - 40 : TCP_MSS;
    return m < 536 ? 536 : m > IP4_MAX - 40 ? IP4_MAX - 40 : m;
}

/* a random initial sequence number (RFC 6528 asks for unpredictable) */
static long new_iss(void) { return krandom() % M32; }

/* send one segment: data from the send ring at seq, n bytes; what IP
 * said (-ENOBUFS: the device's queue is full; -EMSGSIZE: too big for
 * the route now) */
static long tcp_seg(struct tcb *t, long seq, long flags, long n)
{
    /* toward lo, the segment is built in the slot of lo's queue it will
     * wait in (lo_txbuf), so lo does not copy it again; toward a device
     * that sends from buffers of its own (the GMAC), in the one it will
     * go out of (net_txbuf), so its driver copies nothing: on the
     * VisionFive 2 that copy was a sixth of a segment's cost */
    u8 *h = obuf;
    long hop;
    int ri = route(t->raddr, &hop), lo = is_lo(ri);
    if (lo && n) {
        h = lo_txbuf();
        if (!h) return -ENOBUFS;
        h += ETH_HLEN;
        tx_lobuf = h;
    } else if (n && ri >= 0) {
        u8 *b = net_txbuf(ri);
        if (b) { h = b + ETH_HLEN; tx_devbuf = h; }
    }
    u8 *p = h + 20;
    int syn = (flags & T_SYN) != 0;
    long hl = syn ? (t->wide ? 28 : 24) : 20;
    put16(p, t->lport);
    put16(p + 2, t->rport);
    put32(p + 4, seq);
    put32(p + 8, flags & T_ACK ? t->rcv_nxt : 0);
    if (flags & T_ACK) t->ackpend = 0;
    p[12] = (u8)(hl / 4 * 16);
    p[13] = (u8)flags;
    long win = tcp_win_encode(tcp_bufsize(t) - t->rlen, t->rcv_shift, syn);
    put16(p + 14, win);
    if ((flags & (T_ACK | T_RST)) == T_ACK) {
        long edge = seqadd(t->rcv_nxt, tcp_win_decode(win, t->rcv_shift, syn));
        if (syn || seqdiff(edge, t->rcv_adv) > 0) t->rcv_adv = edge;
    }
    put32(p + 16, 0);                            /* checksum, urgent */
    if (syn) { long m = tcp_lmss(t->raddr); p[20] = 2; p[21] = 4; put16(p + 22, t->mss_cap && t->mss_cap < m ? t->mss_cap : m); }
    if (hl == 28) { tcp_write_ws(p + 24); p[27] = INET4_WS_SHIFT; }
    if (n) {
        long cap = tcp_bufsize(t);
        long at = (t->shead + seqdiff(seq, t->snd_una)) % cap;
        ring_read(p + hl, tcp_sbuf(t), cap, at, n);
    }
    long r = ip_send_csum(h, t->laddr, t->raddr, IPPROTO_TCP, hl + n, t->ttl + t->tos * 256, 16);
    if (tx_lobuf) { tx_lobuf = 0; lo_txdone(); }
    tx_devbuf = 0;
    return r;
}

static void tcp_ack(struct tcb *t) { tcp_seg(t, t->snd_nxt, T_ACK, 0); }

static void rtx_arm(struct tcb *t) { if (!t->rtx_at) t->rtx_at = clock_ms() + t->rto; }

/* send what the window allows, then the FIN if it is due */
#define TCP_NOLIMIT 1000000000                  /* lo's cwnd and the first ssthresh: no limit */

static void tcp_cc_start(struct tcb *t)
{
    long hop;
    int lo = is_lo(route(t->raddr, &hop));
    long iw = 2 * t->mss > 14600 ? 2 * t->mss : 14600;
    t->cwnd = lo ? TCP_NOLIMIT : 10 * t->mss < iw ? 10 * t->mss : iw;
    t->ssthresh = TCP_NOLIMIT;
    t->cabytes = 0;
    t->inrec = 0;
    t->recover = t->snd_una;
}

static void tcp_output(struct tcb *t)
{
    if (t->state < ESTAB || t->state == TIME_WAIT) return;
    if (!t->cwnd) tcp_cc_start(t);
    long dataend = seqadd(t->snd_una, t->slen);
    long wnd = t->snd_wnd < t->cwnd ? t->snd_wnd : t->cwnd;
    for (;;) {
        long off = seqdiff(t->snd_nxt, t->snd_una);
        if (off > t->slen) break;                 /* the FIN is out */
        long k = t->slen - off, room = wnd - off;
        if (k > room) k = room;
        if (k > t->mss) k = t->mss;
        if (k <= 0) break;
        long r = tcp_seg(t, t->snd_nxt, T_ACK | T_PSH, k);
        if (r == -ENOBUFS) { t->txblocked = 1; rtx_arm(t); return; }   /* again on the next ACK or tick */
        if (r == -EMSGSIZE) {                   /* the route's MTU is smaller now */
            long m = tcp_lmss(t->raddr);
            if (m < t->mss) { t->mss = m; continue; }
        }
        t->txblocked = 0;
        t->snd_nxt = seqadd(t->snd_nxt, k);
        rtx_arm(t);
    }
    /* not while a writer copies in without the lock: its bytes come
     * before the FIN (a shutdown from another thread meanwhile) */
    if (t->finq && t->snd_nxt == dataend && !t->sbusy &&
        (t->state == FIN_WAIT1 || t->state == CLOSING || t->state == LAST_ACK)) {
        if (tcp_seg(t, t->snd_nxt, T_FIN | T_ACK, 0) == -ENOBUFS) { t->txblocked = 1; rtx_arm(t); return; }
        t->snd_nxt = seqadd(t->snd_nxt, 1);
        rtx_arm(t);
    }
    if (seqdiff(t->snd_nxt, t->snd_max) > 0) t->snd_max = t->snd_nxt;
    if (t->slen > 0 && t->snd_wnd == 0) rtx_arm(t);   /* to probe the window */
}

static void tcp_drop(struct tcb *t, int err)
{
    t->ackpend = t->wakepend = t->txblocked = 0;
    t->err = err;
    t->state = CLOSED;
    t->rtx_at = 0;
    if (t->sock) sock_wakeup(t->sock);
    else if (!t->parent) tcb_free(t);
}

static void tcp_reset(struct tcb *t)
{
    if (t->state >= SYN_RCVD && t->state != TIME_WAIT) tcp_seg(t, t->snd_nxt, T_RST | T_ACK, 0);
}

/* the user is done sending: queue the FIN */
static void tcp_fin(struct tcb *t)
{
    if (t->finq) return;
    t->finq = 1;
    if (t->state == ESTAB || t->state == SYN_RCVD) t->state = FIN_WAIT1;
    else if (t->state == CLOSE_WAIT) t->state = LAST_ACK;
    tcp_output(t);
}

#include "tcp_sock.h"

/* ---- the network's side ---- */

static void tcp_rst_reply(long src, long dst, u8 *p, long n, long dlen)
{
    long flags = p[13];
    u8 *o = obuf + 20;
    if (flags & T_RST) return;
    put16(o, get16(p + 2));
    put16(o + 2, get16(p));
    if (flags & T_ACK) { put32(o + 4, get32(p + 8)); put32(o + 8, 0); o[13] = T_RST; }
    else {
        put32(o + 4, 0);
        put32(o + 8, seqadd(get32(p + 4), dlen + (flags & T_SYN ? 1 : 0) + (flags & T_FIN ? 1 : 0)));
        o[13] = T_RST | T_ACK;
    }
    o[12] = 80;
    put16(o + 14, 0);
    put32(o + 16, 0);
    put16(o + 16, net_csum_fold(net_csum(o, 20, pseudo(dst, src, IPPROTO_TCP, 20))));
    ip_send(dst, src, IPPROTO_TCP, 20);
}

static void tcp_peer_syn(struct tcb *t, u8 *p, long hl)
{
    int shift;
    t->mss = tcp_syn_opts(p, (int)hl, (int)tcp_lmss(t->raddr), &shift);
    if (t->mss_cap && t->mss > t->mss_cap) t->mss = t->mss_cap;
    if (t->state != SYN_SENT && shift >= 0) tcp_widen(t);
    if (shift < 0) tcp_unwiden(t);
    t->snd_shift = t->wide ? shift : 0;
    t->rcv_shift = t->wide ? INET4_WS_SHIFT : 0;
    t->snd_wnd = get16(p + 14);           /* SYN windows are always unscaled */
    t->snd_wl1 = get32(p + 4);
    t->snd_wl2 = t->snd_una;
}

static void tcp_peer_win(struct tcb *t, long seq, long ack, long field)
{
    long newer = seqdiff(seq, t->snd_wl1);
    if (newer < 0 || (!newer && seqdiff(ack, t->snd_wl2) < 0)) return;
    t->snd_wl1 = seq;
    t->snd_wl2 = ack;
    t->snd_wnd = tcp_win_decode(field, t->snd_shift, 0);
}

/* ---- data received after a hole ---- */

static void ooo_drop(struct tcb *t, int i)
{
    t->nooo--;
    t->ooo[i][0] = t->ooo[t->nooo][0];
    t->ooo[i][1] = t->ooo[t->nooo][1];
}

/* the range [seq, end) is in the ring now: note it, joined with the
 * ranges it overlaps or touches; with more than TCP_OOO one is
 * forgotten (its bytes come again) */
static void ooo_note(struct tcb *t, long seq, long end)
{
    t->ooo[t->nooo][0] = seq;
    t->ooo[t->nooo][1] = end;
    t->nooo++;
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < t->nooo && !again; i++)
            for (int j = i + 1; j < t->nooo && !again; j++) {
                long *a = t->ooo[i], *b = t->ooo[j];
                if (seqdiff(b[0], a[1]) > 0 || seqdiff(a[0], b[1]) > 0) continue;
                if (seqdiff(b[0], a[0]) < 0) a[0] = b[0];
                if (seqdiff(b[1], a[1]) > 0) a[1] = b[1];
                ooo_drop(t, j);
                again = 1;
            }
    }
    if (t->nooo > TCP_OOO) t->nooo = TCP_OOO;
}

/* rcv_nxt moved: the ranges it reached join the readable data */
static void ooo_advance(struct tcb *t)
{
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < t->nooo && !again; i++) {
            long *r = t->ooo[i];
            if (seqdiff(r[0], t->rcv_nxt) > 0) continue;
            long k = seqdiff(r[1], t->rcv_nxt);
            if (k > 0) {
                t->rlen += k;
                t->rcv_nxt = r[1];
            }
            ooo_drop(t, i);
            again = 1;
        }
    }
}

static void tcp_listen_input(struct tcb *l, long src, long dst, u8 *p, long hl)
{
    long flags = p[13];
    if ((flags & (T_SYN | T_ACK | T_RST)) != T_SYN) {
        if (!(flags & T_RST)) tcp_rst_reply(src, dst, p, hl, 0);
        return;
    }
    struct tcb *c;
    if (l->nchild >= l->backlog || !(c = tcb_alloc())) return;   /* the peer tries again */
    c->parent = l;
    l->nchild++;
    c->laddr = dst;
    c->lport = l->lport;
    c->raddr = src;
    c->rport = get16(p);
    c->rcv_nxt = seqadd(get32(p + 4), 1);
    c->iss = new_iss();
    c->snd_una = c->iss;
    c->snd_max = c->snd_nxt = seqadd(c->iss, 1);
    tcp_peer_syn(c, p, hl);
    c->state = SYN_RCVD;
    tcp_seg(c, c->iss, T_SYN | T_ACK, 0);
    rtx_arm(c);
}

/* an acceptable ACK: drop what it covers from the send ring */
static long tcp_flight(struct tcb *t) { return seqdiff(t->snd_max, t->snd_una); }

/* new data acknowledged (before tcp_acked moves snd_una): cwnd grows, or
 * fast recovery resends the next hole or ends */
static void tcp_cc_ack(struct tcb *t, long ack)
{
    long n = seqdiff(ack, t->snd_una);
    if (n <= 0 || !t->cwnd || t->cwnd >= TCP_NOLIMIT) return;
    if (t->inrec) {
        if (seqdiff(ack, t->recover) >= 0) {     /* all that was out at the loss: done */
            long rest = seqdiff(t->snd_max, ack) + t->mss;
            t->cwnd = t->ssthresh < rest ? t->ssthresh : rest;
            t->inrec = 0;
            t->cabytes = 0;
            return;
        }
        long k = t->slen - n < t->mss ? t->slen - n : t->mss;   /* a partial ACK: the next hole */
        if (k > 0) tcp_seg(t, ack, T_ACK, k);
        t->cwnd = (t->cwnd > n ? t->cwnd - n : 0) + t->mss;
        return;
    }
    if (t->cwnd < t->ssthresh) t->cwnd += n < 2 * t->mss ? n : 2 * t->mss;
    else if ((t->cabytes += n) >= t->cwnd) {
        t->cabytes -= t->cwnd;
        t->cwnd += t->mss;
    }
}

/* a loss: half of what is in flight, at least two segments */
static long tcp_halve(struct tcb *t)
{
    long h = tcp_flight(t) / 2;
    return h > 2 * t->mss ? h : 2 * t->mss;
}


static void tcp_acked(struct tcb *t, long ack)
{
    long n = seqdiff(ack, t->snd_una);
    if (n <= 0 || seqdiff(ack, t->snd_max) > 0) return;
    long d = n > t->slen ? t->slen : n;          /* the rest is the SYN or the FIN */
    t->shead = (t->shead + d) % tcp_bufsize(t);
    t->slen -= d;
    t->snd_una = ack;
    if (seqdiff(ack, t->snd_nxt) > 0) t->snd_nxt = ack;
    t->retries = 0;
    t->dupacks = 0;
    t->rto = TCP_RTO;
    t->rtx_at = t->snd_una == t->snd_max ? 0 : clock_ms() + t->rto;
    if (tcp_wspace(t)) t->wakepend = 1;          /* room to write: once per batch, in tcp_flush */
}

static void tcp_input(long src, long dst, u8 *p, long n)
{
    if (n < 20 || (!rx_lo && net_csum_fold(net_csum(p, n, pseudo(src, dst, IPPROTO_TCP, n))) != 0)) return;
    long sport = get16(p), dport = get16(p + 2), seq = get32(p + 4), ack = get32(p + 8);
    long hl = p[12] / 16 * 4, flags = p[13];
    if (hl < 20 || hl > n) return;
    long dlen = n - hl;
    u8 *data = p + hl;
    struct tcb *t = 0, *l = 0;
    for (long i = 0; i < ntcb; i++) {
        struct tcb *x = tcb_at(i);
        if (!x || x->lport != dport) continue;
        if (x->state == LISTEN) { if (!x->laddr || x->laddr == dst) l = x; continue; }
        if (x->state != CLOSED && x->raddr == src && x->rport == sport && x->laddr == dst) t = x;
    }
    if (!t) {
        if (l) tcp_listen_input(l, src, dst, p, hl);
        else tcp_rst_reply(src, dst, p, n, dlen);
        return;
    }
    t->last_rx = clock_ms();                     /* the peer is there: keepalive starts over */
    t->ka_probes = 0;
    if (t->state == SYN_SENT) {
        if ((flags & T_ACK) && ack != t->snd_nxt) { tcp_rst_reply(src, dst, p, n, dlen); return; }
        if (flags & T_RST) { if (flags & T_ACK) tcp_drop(t, ECONNREFUSED); return; }
        if (!(flags & T_SYN) || !(flags & T_ACK)) return;
        t->rcv_nxt = seqadd(seq, 1);
        tcp_peer_syn(t, p, hl);
        t->rcv_adv = t->rcv_nxt;
        t->state = ESTAB;
        tcp_acked(t, ack);
        tcp_ack(t);
        if (t->sock) sock_wakeup(t->sock);
        return;
    }
    /* is the segment in the window? (a zero window takes only an exact seq) */
    long rwin = seqdiff(t->rcv_adv, t->rcv_nxt), off = seqdiff(seq, t->rcv_nxt);
    if (rwin < 0) rwin = 0;
    int ok = off == 0 || (off > 0 && off < rwin) || (off < 0 && off + dlen > 0);
    if (flags & T_RST) {
        /* a RST in TIME_WAIT is ignored (RFC 1337): the connection is
         * over, and what the socket has not read yet must stay. In
         * LAST_ACK and CLOSING the peer's FIN came too, so a socket
         * still reads its data to the end, then end of file. */
        if (t->state == TIME_WAIT) return;
        if (off == 0 || (off > 0 && off < rwin)) {
            if (t->state == SYN_RCVD && t->parent) { t->parent->nchild--; t->parent = 0; tcb_free(t); }
            else if ((t->state == LAST_ACK || t->state == CLOSING) && !t->sock) tcb_free(t);
            else tcp_drop(t, ECONNRESET);
        }
        return;
    }
    if ((flags & T_SYN) && t->state == SYN_RCVD && off == -1) {
        tcp_seg(t, t->iss, T_SYN | T_ACK, 0);
        return;
    }
    if (!ok) { if (dlen || (flags & (T_SYN | T_FIN))) tcp_ack(t); return; }
    if (flags & T_SYN) {                         /* a SYN in the window: the peer restarted */
        tcp_reset(t);
        tcp_drop(t, ECONNRESET);
        return;
    }
    if (!(flags & T_ACK)) return;
    if (t->state == SYN_RCVD) {
        if (ack != t->snd_nxt) { tcp_rst_reply(src, dst, p, n, dlen); return; }
        t->state = t->finq ? FIN_WAIT1 : ESTAB;
        tcp_peer_win(t, seq, ack, get16(p + 14));
        tcp_acked(t, ack);
        if (t->parent && t->parent->sock) sock_wakeup(t->parent->sock);
    } else if (seqdiff(ack, t->snd_una) >= 0 && seqdiff(ack, t->snd_max) <= 0) {
        long field = get16(p + 14);
        tcp_peer_win(t, seq, ack, field);
        /* a duplicate ACK (RFC 5681): nothing new acknowledged, no data,
         * the same window, data outstanding; a window update or a reply
         * to a probe of a zero window is none */
        if (ack == t->snd_una && dlen == 0 && t->snd_una != t->snd_max && !(flags & (T_SYN | T_FIN)) &&
            field == t->last_win && t->snd_wnd > 0) {
            if (++t->dupacks == 3 && !t->inrec && t->cwnd && t->cwnd < TCP_NOLIMIT &&
                seqdiff(t->snd_una, t->recover) >= 0) {     /* the peer holds what came after a lost segment */
                long k = t->slen < t->mss ? t->slen : t->mss;
                t->ssthresh = tcp_halve(t);
                t->recover = t->snd_max;
                t->inrec = 1;
                t->cwnd = t->ssthresh + 3 * t->mss;
                if (k > 0) tcp_seg(t, t->snd_una, T_ACK, k);
            } else if (t->dupacks == 3 && (!t->cwnd || t->cwnd >= TCP_NOLIMIT)) {
                long k = t->slen < t->mss ? t->slen : t->mss;   /* lo: fast retransmit alone */
                if (k > 0) tcp_seg(t, t->snd_una, T_ACK, k);
            } else if (t->dupacks > 3 && t->inrec) t->cwnd += t->mss;   /* one more left the network */
        } else if (field != t->last_win) t->dupacks = 0;
        t->last_win = field;
        tcp_cc_ack(t, ack);
        tcp_acked(t, ack);
    }
    int finacked = t->finq && t->snd_una == t->snd_max && t->slen == 0;
    if (t->state == FIN_WAIT1 && finacked) { t->state = FIN_WAIT2; if (!t->sock) t->until = clock_ms() + TCP_FW2_MS; }
    if (t->state == CLOSING && finacked) { t->state = TIME_WAIT; t->until = clock_ms() + TCP_TW_MS; }
    if (t->state == LAST_ACK && finacked) { tcb_free(t); return; }
    /* data: in order, or after a hole (kept in the ring) */
    int need_ack = 0, delay = 1;
    if (off < 0) {                               /* the front was here already */
        delay = 0;
        long skip = -off;
        if (skip > dlen) skip = dlen;
        data += skip;
        dlen -= skip;
        seq = seqadd(seq, skip);
        if (flags & T_FIN && dlen == 0 && skip == -off) off = 0;
        else off = seqdiff(seq, t->rcv_nxt);
        need_ack = 1;
    }
    if (off != 0) {                              /* after a hole: into the ring, the hole acknowledged */
        if (off > 0 && dlen > 0 && t->sock && (t->state == ESTAB || t->state == FIN_WAIT1 || t->state == FIN_WAIT2)) {
            long k = dlen > rwin - off ? rwin - off : dlen;
            if (k > 0) {
                long cap = tcp_bufsize(t);
                ring_write(tcp_rbuf(t), cap, (t->rhead + t->rlen + off) % cap, data, k);
                ooo_note(t, seq, seqadd(seq, k));
                if ((flags & T_FIN) && k == dlen) {   /* taken when rcv_nxt reaches it */
                    t->finooo = 1;
                    t->finseq = seqadd(seq, k);
                }
            }
        }
        tcp_ack(t);
        return;
    }
    if (dlen > 0 && !t->sock && !t->parent) {    /* its program closed it: nobody will read */
        tcp_reset(t);                            /* so the peer stops sending (RFC 1122 4.2.2.13) */
        tcb_free(t);
        return;
    }
    if (dlen > 0 && (t->state == ESTAB || t->state == FIN_WAIT1 || t->state == FIN_WAIT2)) {
        long k = dlen > rwin ? rwin : dlen;
        long cap = tcp_bufsize(t);
        ring_write(tcp_rbuf(t), cap, (t->rhead + t->rlen) % cap, data, k);
        t->rlen += k;
        t->rcv_nxt = seqadd(t->rcv_nxt, k);
        if (t->nooo) {
            long before = t->rcv_nxt;
            delay = 0;                           /* a hole filled: tell the sender now */
            ooo_advance(t);
            if (t->rcv_nxt != before) flags = flags - (flags & T_FIN);   /* a FIN here was not the last byte */
            if (t->finooo && t->rcv_nxt == t->finseq) {        /* the FIN that came after the hole */
                t->finooo = 0;
                if (!(flags & T_FIN)) flags = flags + T_FIN;
            }
        }
        if (k < dlen) flags = flags - (flags & T_FIN);   /* the FIN came after what we dropped */
        need_ack = 1;
        t->wakepend = 1;                         /* data to read: once per batch, in tcp_flush */
    }
    if (flags & T_FIN) delay = 0;
    if ((flags & T_FIN) && !t->finrcvd) {
        t->finrcvd = 1;
        t->rcv_nxt = seqadd(t->rcv_nxt, 1);
        need_ack = 1;
        if (t->state == ESTAB) t->state = CLOSE_WAIT;
        else if (t->state == FIN_WAIT1) t->state = finacked ? TIME_WAIT : CLOSING;
        else if (t->state == FIN_WAIT2) t->state = TIME_WAIT;
        if (t->state == TIME_WAIT) { t->until = clock_ms() + TCP_TW_MS; t->rtx_at = 0; }
        if (t->sock) sock_wakeup(t->sock);
    } else if ((flags & T_FIN) && t->state == TIME_WAIT) need_ack = 1;
    long before = t->snd_nxt;
    tcp_output(t);
    if (need_ack && t->snd_nxt == before) {
        if (delay && t->state == ESTAB && ++t->ackpend < 2) return;   /* in_flush sends it */
        tcp_ack(t);
    }
}

/* the ACKs held back for a second segment, and the wakeups of sockets
 * that got data or room: at the end of a driver's batch, of a socket
 * call, and on the timer. One wakeup per batch instead of one per
 * segment (each scans the threads and may send an IPI). */
static void tcp_flush(void)
{
    for (long i = 0; i < ntcb; i++) {
        struct tcb *t = tcb_at(i);
        if (!t) continue;
        if (t->ackpend) {
            if (t->state >= ESTAB && t->state != TIME_WAIT) tcp_ack(t);
            else t->ackpend = 0;
        }
        if (t->wakepend) {
            t->wakepend = 0;
            if (t->sock) sock_wakeup(t->sock);
        }
    }
}

/* the timer, every TICK_MS: retransmissions and the waiting states */
static void tcp_timeout(struct tcb *t)
{
    if (++t->retries > TCP_RETRIES) {
        tcp_reset(t);
        if (t->state == SYN_RCVD && t->parent) { t->parent->nchild--; t->parent = 0; tcb_free(t); }
        else tcp_drop(t, ETIMEDOUT);
        return;
    }
    t->rto = t->rto * 2 > TCP_RTO_MAX ? TCP_RTO_MAX : t->rto * 2;
    t->rtx_at = clock_ms() + t->rto;
    if (t->state == SYN_SENT) { tcp_seg(t, t->iss, T_SYN, 0); return; }
    if (t->state == SYN_RCVD) { tcp_seg(t, t->iss, T_SYN | T_ACK, 0); return; }
    long flight = seqdiff(t->snd_max, t->snd_una);
    if (t->slen && (t->snd_wnd == 0 || (flight > t->snd_wnd && t->retries == 1))) {
        /* Retransmit across a retracted edge once. At a closed window,
         * a one-byte probe elicits a fresh advertisement. */
        long k = t->snd_wnd ? flight : 1;
        if (k > t->mss) k = t->mss;
        if (k > t->slen) k = t->slen;
        tcp_seg(t, t->snd_una, T_ACK, k);
        if (!flight) t->snd_max = seqadd(t->snd_una, k);
        t->snd_nxt = seqadd(t->snd_una, k);
        return;
    }
    if (t->cwnd && t->cwnd < TCP_NOLIMIT) {      /* a timeout: from one segment again */
        t->ssthresh = tcp_halve(t);
        t->cwnd = t->mss;
        t->cabytes = 0;
        t->inrec = 0;
        t->recover = t->snd_max;
    }
    t->snd_nxt = t->snd_una;                     /* go back and send it all again */
    t->rtx_at = 0;
    tcp_output(t);
    if (!t->rtx_at && t->snd_una != t->snd_max) t->rtx_at = clock_ms() + t->rto;
}

static void tcp_tick(void)
{
    long now = clock_ms();
    for (long i = 0; i < ntcb; i++) {
        struct tcb *t = tcb_at(i);
        if (!t) continue;
        /* TIME_WAIT ends on time, but not while a socket has data to read */
        if (((t->state == TIME_WAIT && !(t->sock && t->rlen > 0)) || (t->state == FIN_WAIT2 && !t->sock)) &&
            t->until && now >= t->until) {
            tcb_free(t);
            continue;
        }
        if (t->rtx_at && now >= t->rtx_at) tcp_timeout(t);
        else if (t->txblocked) tcp_output(t);   /* the device had no room on the last try */
        else if (t->keepalive && !t->rtx_at && (t->state == ESTAB || t->state == CLOSE_WAIT) &&
                 now - t->last_rx >= (t->ka_idle + t->ka_probes * t->ka_intvl) * 1000) {
            if (t->ka_probes >= t->ka_cnt) { tcp_reset(t); tcp_drop(t, ETIMEDOUT); continue; }
            t->ka_probes++;                      /* one byte back: the peer must answer with an ACK */
            tcp_seg(t, seqadd(t->snd_una, M32 - 1), T_ACK, 0);
        }
    }
    tcbs_release(TCACHE);
}

/* connections the module must not leave behind */
static int tcp_busy(void)
{
    for (long i = 0; i < ntcb; i++) if (tcb_at(i)) return 1;
    return 0;
}
