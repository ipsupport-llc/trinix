/* inet4/tcp.h - TCP (part of inet4.c, included there).
 *
 * RFC 793 states, an MSS option, no window scaling, no SACK, no
 * congestion control: the peer's window is the only limit. Segments
 * that arrive out of order are dropped and acknowledged (the peer
 * sends them again). A retransmission timeout goes back to the oldest
 * unacknowledged byte and sends everything again from there, doubling
 * the timeout each time; after TCP_RETRIES the connection is dropped.
 *
 * Sequence numbers are taken mod 2^32 and compared with seqdiff.
 * Every segment with data or a FIN is acknowledged at once.
 */

#define TCACHE 16                       /* tcbs kept for reuse once allocated */
#define TBUF   8192                     /* send and receive buffers, bytes */
#define TCP_MSS 1460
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
    struct socket *sock;                /* 0 once closed by the user (or not yet accepted) */
    struct tcb *parent;                 /* a listener, until accept */
    long laddr, lport, raddr, rport;
    long iss, snd_una, snd_nxt, snd_wnd, mss;
    long rcv_nxt;
    long rto, rtx_at, retries, until;   /* until: TIME_WAIT or FIN_WAIT_2 ends */
    long shead, slen, rhead, rlen;      /* the rings: sbuf from snd_una on, rbuf unread */
    u8 sbuf[TBUF], rbuf[TBUF];
};
/* The connections: a directory (frames, mod_init) of TCP_MAX_CONNS_CAP
 * pointers, each tcb in frames of its own, taken when needed up to
 * net.inet4.tcp.max_conns (tcp_max_conns, the kernel's) and kept in
 * tcp_conns. A tcb is never moved; one freed beyond the first TCACHE
 * gives its frames back on the next tick. ntcb: slots ever used. */
static struct tcb **tcbs;
static long ntcb;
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
    t->used = 1;
    t->mss = 536;
    t->rto = TCP_RTO;
    tcp_conns++;
    return t;
}

static void tcb_free(struct tcb *t)
{
    if (t->sock) { t->sock->pcb = 0; sock_wakeup(t->sock); }
    if (t->used) tcp_conns--;
    t->used = 0;
    t->state = CLOSED;
}

/* the frames of every tcb (mod_exit), or of the unused ones beyond TCACHE */
static void tcbs_release(long from)
{
    for (long i = from; tcbs && i < ntcb; i++)
        if (tcbs[i] && (from == 0 || !tcbs[i]->used)) {
            frames_release(tcbs[i], TCB_FRAMES);
            tcbs[i] = 0;
        }
}

static int tcp_port_used(long port)
{
    for (long i = 0; i < ntcb; i++) {
        struct tcb *x = tcb_at(i);
        if (x && x->lport == port && x->state != TIME_WAIT) return 1;
    }
    return 0;
}

/* a random initial sequence number (RFC 6528 asks for unpredictable) */
static long new_iss(void) { return krandom() % M32; }

/* send one segment: data from the send ring at seq, n bytes */
static void tcp_seg(struct tcb *t, long seq, long flags, long n)
{
    u8 *p = obuf + 20;
    long hl = flags & T_SYN ? 24 : 20;
    put16(p, t->lport);
    put16(p + 2, t->rport);
    put32(p + 4, seq);
    put32(p + 8, flags & T_ACK ? t->rcv_nxt : 0);
    p[12] = (u8)(hl / 4 * 16);
    p[13] = (u8)flags;
    long win = TBUF - t->rlen;
    put16(p + 14, win > 65535 ? 65535 : win);
    put32(p + 16, 0);                            /* checksum, urgent */
    if (hl == 24) { p[20] = 2; p[21] = 4; put16(p + 22, TCP_MSS); }
    long off = seqdiff(seq, t->snd_una);
    for (long i = 0; i < n; i++) p[hl + i] = t->sbuf[(t->shead + off + i) % TBUF];
    put16(p + 16, net_csum_fold(net_csum(p, hl + n, pseudo(t->laddr, t->raddr, IPPROTO_TCP, hl + n))));
    ip_send(t->laddr, t->raddr, IPPROTO_TCP, hl + n);
}

static void tcp_ack(struct tcb *t) { tcp_seg(t, t->snd_nxt, T_ACK, 0); }

static void rtx_arm(struct tcb *t) { if (!t->rtx_at) t->rtx_at = clock_ms() + t->rto; }

/* send what the window allows, then the FIN if it is due */
static void tcp_output(struct tcb *t)
{
    if (t->state < ESTAB || t->state == TIME_WAIT) return;
    long dataend = seqadd(t->snd_una, t->slen);
    for (;;) {
        long off = seqdiff(t->snd_nxt, t->snd_una);
        if (off > t->slen) break;                 /* the FIN is out */
        long k = t->slen - off, room = t->snd_wnd - off;
        if (k > room) k = room;
        if (k > t->mss) k = t->mss;
        if (k <= 0) break;
        tcp_seg(t, t->snd_nxt, T_ACK | T_PSH, k);
        t->snd_nxt = seqadd(t->snd_nxt, k);
        rtx_arm(t);
    }
    if (t->finq && t->snd_nxt == dataend &&
        (t->state == FIN_WAIT1 || t->state == CLOSING || t->state == LAST_ACK)) {
        tcp_seg(t, t->snd_nxt, T_FIN | T_ACK, 0);
        t->snd_nxt = seqadd(t->snd_nxt, 1);
        rtx_arm(t);
    }
    if (t->slen > 0 && t->snd_wnd == 0) rtx_arm(t);   /* to probe the window */
}

static void tcp_drop(struct tcb *t, int err)
{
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

/* ---- the user's side ---- */

static int tcp_create(struct socket *s)
{
    struct tcb *t = tcb_alloc();
    if (!t) return -ENOBUFS;
    t->sock = s;
    s->pcb = t;
    return 0;
}

static int tcp_bind(struct socket *s, long addr, long port)
{
    struct tcb *t = tcb(s);
    if (!t || t->lport) return -EINVAL;
    if (port && tcp_port_used(port)) return -EADDRINUSE;
    if (!port) {
        for (int k = 0; k < 16384 && tcp_port_used(next_tcp); k++)
            next_tcp = next_tcp == 65535 ? 49152 : next_tcp + 1;
        port = next_tcp;
        next_tcp = next_tcp == 65535 ? 49152 : next_tcp + 1;
    }
    t->laddr = addr;
    t->lport = port;
    return 0;
}

static int tcp_listen(struct socket *s, int backlog)
{
    struct tcb *t = tcb(s);
    if (!t || (t->state != CLOSED && t->state != LISTEN)) return -EINVAL;
    if (!t->lport) tcp_bind(s, 0, 0);
    t->state = LISTEN;
    t->backlog = backlog < 1 ? 1 : backlog;        /* the core caps it at net.core.somaxconn */
    return 0;
}

static int tcp_accept(struct socket *s, struct socket *ns)
{
    struct tcb *l = tcb(s);
    if (!l || l->state != LISTEN) return -EINVAL;
    for (long i = 0; i < ntcb; i++) {
        struct tcb *c = tcb_at(i);
        if (!c || c->parent != l || c->state < ESTAB) continue;
        c->parent = 0;
        l->nchild--;
        c->sock = ns;
        ns->pcb = c;
        return 0;
    }
    return -EAGAIN;
}

static int tcp_connect(struct socket *s, long addr, long port)
{
    struct tcb *t = tcb(s);
    if (!t) return -EINVAL;
    if (s->connecting) {                          /* the call again, after a wait */
        if (t->state == SYN_SENT) return -EAGAIN;
        if (t->state >= ESTAB) return 0;
        int e = t->err;
        t->err = 0;
        return e ? -e : -ECONNREFUSED;
    }
    if (t->state == LISTEN) return -EINVAL;
    if (t->state != CLOSED) return -EISCONN;
    if (!port || !addr) return -EINVAL;
    long hop;
    if (route(addr, &hop) < 0) return -ENETUNREACH;
    if (!t->lport) tcp_bind(s, 0, 0);
    if (!t->laddr) t->laddr = src_for(addr);
    t->raddr = addr;
    t->rport = port;
    t->iss = new_iss();
    t->snd_una = t->iss;
    t->snd_nxt = seqadd(t->iss, 1);
    t->snd_wnd = 0;
    t->state = SYN_SENT;
    t->err = 0;
    tcp_seg(t, t->iss, T_SYN, 0);
    rtx_arm(t);
    return -EINPROGRESS;
}

static long tcp_send(struct socket *s, u8 *buf, long n)
{
    struct tcb *t = tcb(s);
    if (!t) return -ENOTCONN;
    if (t->err) return -t->err;
    if (t->finq) return -EPIPE;
    if (t->state == SYN_SENT || t->state == SYN_RCVD) return -EAGAIN;
    if (t->state != ESTAB && t->state != CLOSE_WAIT) return t->state == CLOSED ? -ENOTCONN : -EPIPE;
    long room = TBUF - t->slen;
    if (room <= 0) return -EAGAIN;
    if (n > room) n = room;
    for (long i = 0; i < n; i++) t->sbuf[(t->shead + t->slen + i) % TBUF] = buf[i];
    t->slen += n;
    tcp_output(t);
    return n;
}

static long tcp_recv(struct socket *s, u8 *buf, long n, long flags)
{
    struct tcb *t = tcb(s);
    if (!t) return 0;
    if (t->rlen == 0) {
        if (t->finrcvd) return 0;
        if (t->err) { int e = t->err; t->err = 0; return e == ECONNRESET || e == ETIMEDOUT ? -e : 0; }
        if (t->state == CLOSED) return 0;
        if (t->state == LISTEN) return -ENOTCONN;
        return -EAGAIN;
    }
    if (n > t->rlen) n = t->rlen;
    for (long i = 0; i < n; i++) buf[i] = t->rbuf[(t->rhead + i) % TBUF];
    if (flags & 2) return n;                      /* MSG_PEEK */
    long before = TBUF - t->rlen;
    t->rhead = (t->rhead + n) % TBUF;
    t->rlen -= n;
    /* the window opened; after the peer's FIN nothing more comes, and an
     * ACK then could only meet a peer already gone (and its RST) */
    if (before < t->mss && TBUF - t->rlen >= t->mss && t->state >= ESTAB && !t->finrcvd) tcp_ack(t);
    return n;
}

static long tcp_poll(struct socket *s)
{
    struct tcb *t = tcb(s);
    long r = 0;
    if (!t) return POLLIN | POLLHUP;
    if (t->state == LISTEN) {
        for (long i = 0; i < ntcb; i++)
            if (tcb_at(i) && tcbs[i]->parent == t && tcbs[i]->state >= ESTAB) r = POLLIN;
        return r;
    }
    if (t->rlen > 0 || t->finrcvd || t->err || t->state == CLOSED) r = r | POLLIN;
    if ((t->state == ESTAB || t->state == CLOSE_WAIT) && t->slen < TBUF && !t->finq) r = r | POLLOUT;
    if (t->err) r = r | POLLERR;
    if (t->state == CLOSED && t->err) r = r | POLLHUP | POLLOUT;
    return r;
}

static int tcp_shutdown(struct socket *s, int how)
{
    struct tcb *t = tcb(s);
    if (t && how != 0) tcp_fin(t);
    return 0;
}

static void tcp_close(struct socket *s)
{
    struct tcb *t = tcb(s);
    s->pcb = 0;
    if (!t) return;
    t->sock = 0;
    if (t->state == LISTEN) {                     /* the children nobody accepted */
        for (long i = 0; i < ntcb; i++) {
            struct tcb *c = tcb_at(i);
            if (c && c->parent == t) { tcp_reset(c); c->parent = 0; tcb_free(c); }
        }
        tcb_free(t);
    } else if (t->state == CLOSED || t->state == SYN_SENT) tcb_free(t);
    else if (t->rlen > 0) { tcp_reset(t); tcb_free(t); }   /* unread data: abort, as RFC 2525 says */
    else {
        tcp_fin(t);
        if (t->state == FIN_WAIT2) t->until = clock_ms() + TCP_FW2_MS;
    }
}

static int tcp_getname(struct socket *s, char *a, long *alen, int peer)
{
    struct tcb *t = tcb(s);
    if (!t) return -ENOTCONN;
    if (peer && t->state < SYN_SENT) return -ENOTCONN;
    if (peer) sin_put(a, alen, t->raddr, t->rport);
    else sin_put(a, alen, t->laddr, t->lport);
    return 0;
}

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

static long peer_mss(u8 *p, long hl)
{
    for (long i = 20; i + 1 < hl;) {
        if (p[i] == 0) break;
        if (p[i] == 1) { i++; continue; }
        if (p[i] == 2 && p[i + 1] == 4 && i + 3 < hl) {
            long m = get16(p + i + 2);
            return m < 64 ? 64 : m > TCP_MSS ? TCP_MSS : m;
        }
        if (p[i + 1] < 2) break;
        i += p[i + 1];
    }
    return 536;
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
    c->snd_wnd = get16(p + 14);
    c->mss = peer_mss(p, hl);
    c->iss = new_iss();
    c->snd_una = c->iss;
    c->snd_nxt = seqadd(c->iss, 1);
    c->state = SYN_RCVD;
    tcp_seg(c, c->iss, T_SYN | T_ACK, 0);
    rtx_arm(c);
}

/* an acceptable ACK: drop what it covers from the send ring */
static void tcp_acked(struct tcb *t, long ack)
{
    long n = seqdiff(ack, t->snd_una);
    if (n <= 0 || seqdiff(ack, t->snd_nxt) > 0) return;
    long d = n > t->slen ? t->slen : n;          /* the rest is the SYN or the FIN */
    t->shead = (t->shead + d) % TBUF;
    t->slen -= d;
    t->snd_una = ack;
    t->retries = 0;
    t->rto = TCP_RTO;
    t->rtx_at = t->snd_una == t->snd_nxt ? 0 : clock_ms() + t->rto;
    if (t->sock) sock_wakeup(t->sock);
}

static void tcp_input(long src, long dst, u8 *p, long n)
{
    if (n < 20 || net_csum_fold(net_csum(p, n, pseudo(src, dst, IPPROTO_TCP, n))) != 0) return;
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
    if (t->state == SYN_SENT) {
        if ((flags & T_ACK) && ack != t->snd_nxt) { tcp_rst_reply(src, dst, p, n, dlen); return; }
        if (flags & T_RST) { if (flags & T_ACK) tcp_drop(t, ECONNREFUSED); return; }
        if (!(flags & T_SYN) || !(flags & T_ACK)) return;
        t->rcv_nxt = seqadd(seq, 1);
        t->mss = peer_mss(p, hl);
        t->snd_wnd = get16(p + 14);
        t->state = ESTAB;
        tcp_acked(t, ack);
        tcp_ack(t);
        if (t->sock) sock_wakeup(t->sock);
        return;
    }
    /* is the segment in the window? (a zero window takes only an exact seq) */
    long rwin = TBUF - t->rlen, off = seqdiff(seq, t->rcv_nxt);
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
    if (!ok) { if (dlen || (flags & (T_SYN | T_FIN))) tcp_ack(t); return; }
    if (flags & T_SYN) {                         /* a SYN in the window: the peer restarted */
        if (t->state == SYN_RCVD && off == -1) { tcp_seg(t, t->iss, T_SYN | T_ACK, 0); return; }
        tcp_reset(t);
        tcp_drop(t, ECONNRESET);
        return;
    }
    if (!(flags & T_ACK)) return;
    if (t->state == SYN_RCVD) {
        if (ack != t->snd_nxt) { tcp_rst_reply(src, dst, p, n, dlen); return; }
        t->state = t->finq ? FIN_WAIT1 : ESTAB;
        t->snd_wnd = get16(p + 14);
        tcp_acked(t, ack);
        if (t->parent && t->parent->sock) sock_wakeup(t->parent->sock);
    } else if (seqdiff(ack, t->snd_una) >= 0 && seqdiff(ack, t->snd_nxt) <= 0) {
        t->snd_wnd = get16(p + 14);
        tcp_acked(t, ack);
    }
    int finacked = t->finq && t->snd_una == t->snd_nxt && t->slen == 0;
    if (t->state == FIN_WAIT1 && finacked) { t->state = FIN_WAIT2; if (!t->sock) t->until = clock_ms() + TCP_FW2_MS; }
    if (t->state == CLOSING && finacked) { t->state = TIME_WAIT; t->until = clock_ms() + TCP_TW_MS; }
    if (t->state == LAST_ACK && finacked) { tcb_free(t); return; }
    /* data, in order only */
    int need_ack = 0;
    if (off < 0) {                               /* the front was here already */
        long skip = -off;
        if (skip > dlen) skip = dlen;
        data += skip;
        dlen -= skip;
        seq = seqadd(seq, skip);
        if (flags & T_FIN && dlen == 0 && skip == -off) off = 0;
        else off = seqdiff(seq, t->rcv_nxt);
        need_ack = 1;
    }
    if (off != 0) { tcp_ack(t); return; }        /* out of order: dropped */
    if (dlen > 0 && !t->sock && !t->parent) {    /* its program closed it: nobody will read */
        tcp_reset(t);                            /* so the peer stops sending (RFC 1122 4.2.2.13) */
        tcb_free(t);
        return;
    }
    if (dlen > 0 && (t->state == ESTAB || t->state == FIN_WAIT1 || t->state == FIN_WAIT2)) {
        long k = dlen > rwin ? rwin : dlen;
        for (long i = 0; i < k; i++) t->rbuf[(t->rhead + t->rlen + i) % TBUF] = data[i];
        t->rlen += k;
        t->rcv_nxt = seqadd(t->rcv_nxt, k);
        if (k < dlen) flags = flags - (flags & T_FIN);   /* the FIN came after what we dropped */
        need_ack = 1;
        if (t->sock) sock_wakeup(t->sock);
    }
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
    if (need_ack && t->snd_nxt == before) tcp_ack(t);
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
    if (t->snd_wnd == 0 && t->slen > 0) {        /* probe the closed window with one byte */
        tcp_seg(t, t->snd_una, T_ACK, 1);
        return;
    }
    t->snd_nxt = t->snd_una;                     /* go back and send it all again */
    t->rtx_at = 0;
    tcp_output(t);
    if (!t->rtx_at && t->snd_una != t->snd_nxt) t->rtx_at = clock_ms() + t->rto;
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
    }
    tcbs_release(TCACHE);
}

/* connections the module must not leave behind */
static int tcp_busy(void)
{
    for (long i = 0; i < ntcb; i++) if (tcb_at(i)) return 1;
    return 0;
}
