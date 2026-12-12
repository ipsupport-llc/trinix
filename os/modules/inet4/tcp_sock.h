/* TCP socket operations (included by tcp.h). */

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
    if (port && tcp_port_used(port, s->reuseaddr)) return -EADDRINUSE;
    if (!port) {
        for (int k = 0; k < 16384 && tcp_port_used(next_tcp, 0); k++)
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
    tcp_unlink(t);
    t->rport = 0;
    tcp_link(t);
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
    tcp_unlink(t);
    t->raddr = addr;
    t->rport = port;
    tcp_link(t);
    t->gen = ++tcp_gens;                 /* a new connection in this tcb (after a reset) */
    t->iss = new_iss();
    t->snd_una = t->iss;
    t->snd_max = t->snd_nxt = seqadd(t->iss, 1);
    t->snd_wnd = 0;
    t->snd_shift = t->rcv_shift = 0;
    tcp_unwiden(t);
    t->shead = t->slen = t->rhead = t->rlen = 0;
    t->finq = t->finrcvd = t->retries = 0;
    t->nooo = t->dupacks = t->ackpend = t->wakepend = t->txblocked = t->finooo = 0;   /* nothing of a */
    t->last_win = 0;                                                                     /* reset one */
    t->rto = TCP_RTO;
    tcp_widen(t);
    t->state = SYN_SENT;
    t->err = 0;
    tcp_seg(t, t->iss, T_SYN, 0);
    rtx_arm(t);
    return -EINPROGRESS;
}

/* room to send: the bytes that fit, or an error */
static long tcp_room(struct tcb *t)
{
    if (!t) return -ENOTCONN;
    if (t->err) return -t->err;
    if (t->finq) return -EPIPE;
    if (t->state == SYN_SENT || t->state == SYN_RCVD) return -EAGAIN;
    if (t->state != ESTAB && t->state != CLOSE_WAIT) return t->state == CLOSED ? -ENOTCONN : -EPIPE;
    long room = tcp_bufsize(t) - t->slen;
    return room > 0 ? room : -EAGAIN;
}

static long tcp_send(struct socket *s, u8 *buf, long n)
{
    struct tcb *t = tcb(s);
    long room = tcp_room(t), cap;
    if (room < 0) return room;
    if (t->sbusy) { t->swait = 1; return -EAGAIN; }   /* tcp_send_user copies in without the lock */
    if (n > room) n = room;
    if (!t->wide && t->shead + t->slen + n > TCP_INLINE && !ring_room(&t->send_ring, t->sbuf)) return -ENOBUFS;
    cap = tcp_bufsize(t);
    ring_write(tcp_sbuf(t), cap, (t->shead + t->slen) % cap, buf, n);
    t->slen += n;
    tcp_output(t);
    return n;
}

/* send straight from the caller's memory (ops.send_user): no bounce */
static long tcp_send_user(struct socket *s, long va, long n)
{
    struct tcb *t = tcb(s);
    long room = tcp_room(t);
    if (room < 0) return room;
    if (n > room) n = room;
    if (t->sbusy) { t->swait = 1; return -EAGAIN; }   /* another thread copies in: after it */
    long cap = tcp_bufsize(t), at = (t->shead + t->slen) % cap, k = cap - at;
    if (!t->wide && t->shead + t->slen + n > TCP_INLINE && !ring_room(&t->send_ring, t->sbuf)) return -ENOBUFS;
    u8 *ring = tcp_sbuf(t);
    if (n >= SOCK_COPY_MIN && t->wide) {
        /* without the lock: the end of the queued bytes stays where it
         * is while ACKs move shead (slen goes down by as much), and
         * tcp_output sends none of the span (nor a FIN) until slen
         * takes it in. Only the expanded rings: frames of their own,
         * which a new connection in this tcb cannot be given meanwhile
         * (the short ones may be in the tcb). */
        if (n > SOCK_COPY_MAX) n = SOCK_COPY_MAX;
        long gen = t->gen;
        t->sbusy = 1;
        long r = sock_ring_copy(s, va, ring, cap, at, n, 0);
        int mine = tcb(s) == t;                  /* else freed (and maybe another's): its flags are not ours */
        if (mine) {                              /* set by us, untouched by a reconnect */
            t->sbusy = 0;
            if (t->swait) { t->swait = 0; sock_wakeup(s); }
        }
        if (r == -EBADF) { sock_close_now(s); return r; }   /* its FIN may go now */
        if (!mine || t->gen != gen) return r < 0 ? r : -EPIPE;   /* the connection went meanwhile */
        /* a reset or a shutdown meanwhile: the bytes do not go (and a
         * FIN held back for them goes now) */
        long ok = r < 0 ? r : t->err ? -t->err : t->finq || (t->state != ESTAB && t->state != CLOSE_WAIT) ? -EPIPE : 0;
        if (ok < 0) { tcp_output(t); return ok; }
        t->slen += n;
        tcp_output(t);
        return n;
    }
    if (k > n) k = n;
    if (copyin(cur, (char *)ring + at, va, k) < 0) return -EFAULT;
    if (k < n && copyin(cur, (char *)ring, va + k, n - k) < 0) return -EFAULT;
    t->slen += n;
    tcp_output(t);
    return n;
}

/* nothing to read: 0 at the end, an error, or -EAGAIN; 1: there is data */
static long tcp_readable(struct tcb *t)
{
    if (t->rlen > 0) return 1;
    if (t->finrcvd) return 0;
    if (t->err) { int e = t->err; t->err = 0; return e == ECONNRESET || e == ETIMEDOUT ? -e : 0; }
    if (t->state == CLOSED) return 0;
    if (t->state == LISTEN) return -ENOTCONN;
    return -EAGAIN;
}

static long tcp_consumed(struct tcb *t, long n);

static long tcp_recv(struct socket *s, u8 *buf, long n, long flags)
{
    struct tcb *t = tcb(s);
    if (!t) return 0;
    long ok = tcp_readable(t);
    if (ok != 1) return ok;
    if (t->rbusy) { t->rwait = 1; return -EAGAIN; }   /* tcp_recv_user copies out without the lock */
    if (n > t->rlen) n = t->rlen;
    long cap = tcp_bufsize(t);
    ring_read(buf, tcp_rbuf(t), cap, t->rhead, n);
    if (flags & 2) return n;                      /* MSG_PEEK */
    return tcp_consumed(t, n);
}

/* recv straight into the caller's memory (ops.recv_user): no bounce */
static long tcp_recv_user(struct socket *s, long va, long n, long flags)
{
    struct tcb *t = tcb(s);
    if (!t) return 0;
    long ok = tcp_readable(t);
    if (ok != 1) return ok;
    if (t->rbusy) { t->rwait = 1; return -EAGAIN; }   /* another thread copies out: after it */
    if (n > t->rlen) n = t->rlen;
    long cap = tcp_bufsize(t), k = cap - t->rhead;
    u8 *ring = tcp_rbuf(t);
    if (n >= SOCK_COPY_MIN && t->wide && !(flags & 2)) {
        /* without the lock: arrivals append past rhead + rlen, so the
         * span read stays as it is until tcp_consumed lets it go (a
         * reset leaves the ring as it is); expanded rings only, as in
         * tcp_send_user. Meanwhile another reader of the socket waits:
         * a nonblocking one gets EAGAIN even with more bytes there. */
        if (n > SOCK_COPY_MAX) n = SOCK_COPY_MAX;
        long gen = t->gen;
        t->rbusy = 1;
        long r = sock_ring_copy(s, va, ring, cap, t->rhead, n, 1);
        int mine = tcb(s) == t;
        if (mine) {
            t->rbusy = 0;
            if (t->rwait) { t->rwait = 0; sock_wakeup(s); }
        }
        if (r == -EBADF) { sock_close_now(s); return r; }
        if (!mine || t->gen != gen) return r < 0 ? r : n;   /* the bytes were the user's before it went */
        if (r < 0) return r;
        return tcp_consumed(t, n);
    }
    if (k > n) k = n;
    if (copyout(cur, va, (char *)ring + t->rhead, k) < 0) return -EFAULT;
    if (k < n && copyout(cur, va + k, (char *)ring, n - k) < 0) return -EFAULT;
    if (flags & 2) return n;                      /* MSG_PEEK */
    return tcp_consumed(t, n);
}

/* n bytes were read: the ring moves on, and an opened window is told */
static long tcp_consumed(struct tcb *t, long n)
{
    long cap = tcp_bufsize(t);
    long before = seqdiff(t->rcv_adv, t->rcv_nxt);
    t->rhead = (t->rhead + n) % cap;
    t->rlen -= n;
    if (!t->rlen && !t->nooo && !t->wide) {
        t->rhead = 0;
        ring_free(&t->recv_ring);
    }
    /* the window opened; after the peer's FIN nothing more comes, and an
     * ACK then could only meet a peer already gone (and its RST) */
    long after = tcp_win_encode(cap - t->rlen, t->rcv_shift, 0);
    if (t->state >= ESTAB && !t->finrcvd &&
        ((before <= t->rcv_shift && after) || (before < t->mss && tcp_win_decode(after, t->rcv_shift, 0) >= t->mss)))
        tcp_ack(t);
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
    if ((t->state == ESTAB || t->state == CLOSE_WAIT) && tcp_wspace(t) && !t->finq) r = r | POLLOUT;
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
    else if (s->linger == 1) { tcp_reset(t); tcb_free(t); }   /* SO_LINGER with 0 s: abort, a RST */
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

