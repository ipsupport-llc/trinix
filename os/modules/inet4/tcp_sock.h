/* TCP socket operations (included by tcp.h). */

/* ---- the user's side ---- */

static int tcp_create(struct socket *s)
{
    struct tcb *t = tcb_alloc();
    if (!t) return -ENOBUFS;
    t->sock = s;
    s->pcb = t;
    tcp_publish(t, &s->wait.lock);
    return 0;
}

static int tcp_bind(struct socket *s, long addr, long port)
{
    struct tcb *t = tcb(s);
    if (!t || t->lport) return -EINVAL;
    for (int k = 0; k < 16384; k++) {
        long p = port ? port : next_tcp;
        if (!port) next_tcp = next_tcp == 65535 ? 49152 : next_tcp + 1;
        net_take(&stripes[p % 128], NET_INDEX);
        int taken = port_locked(p, port && s->reuseaddr);
        if (!taken) {
            t->laddr = addr;
            t->lport = p;
            bind_link(t, p);
        }
        net_drop(&stripes[p % 128]);
        if (!taken) return 0;
        if (port) break;
    }
    return -EADDRINUSE;
}

static int tcp_listen(struct socket *s, int backlog)
{
    struct tcb *t = tcb(s);
    if (!t || (t->state != CLOSED && t->state != LISTEN)) return -EINVAL;
    if (!t->lport && tcp_bind(s, 0, 0) < 0) return -EADDRINUSE;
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
    if (!l->nchild) return -EAGAIN;
    long n = count_slots();
    for (long i = 0; i < n; i++) {
        if (owner_of(i) != (long)&s->wait.lock) continue;
        struct tcb *c = slots[i].t;
        if (!c || c->parent != l || c->state < ESTAB) continue;
        c->parent = 0;
        l->nchild--;
        c->sock = ns;
        ns->pcb = c;
        tcp_publish(c, &ns->wait.lock);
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
    if (!t->lport && tcp_bind(s, 0, 0) < 0) return -EADDRINUSE;
    if (!t->laddr) t->laddr = src_for(addr);
    tcp_unlink(t);
    t->raddr = addr;
    t->rport = port;
    tcp_link(t);
    tcp_port(t, -t->lport);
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
    if (n > room) n = room;
    if (!t->wide && t->shead + t->slen + n > TCP_INLINE && !ring_room(&t->send_ring, t->sbuf)) return -ENOBUFS;
    cap = tcp_bufsize(t);
    ring_write(tcp_sbuf(t), cap, (t->shead + t->slen) % cap, buf, n);
    t->slen += n;
    tcp_output(t);
    return n;
}

/* The socket lock stays held through the copy and publication. */
static long tcp_send_user(struct socket *s, struct sockbuf *u, long n)
{
    struct tcb *t = tcb(s);
    long room = tcp_room(t);
    if (room < 0) return room;
    if (n > room) n = room;
    long cap = tcp_bufsize(t), at = (t->shead + t->slen) % cap;
    if (!t->wide && t->shead + t->slen + n > TCP_INLINE && !ring_room(&t->send_ring, t->sbuf)) return -ENOBUFS;
    if (sock_ring_copy(u, tcp_sbuf(t), cap, at, n, 0) < 0) return -EFAULT;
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
    if (n > t->rlen) n = t->rlen;
    long cap = tcp_bufsize(t);
    ring_read(buf, tcp_rbuf(t), cap, t->rhead, n);
    if (flags & 2) return n;                      /* MSG_PEEK */
    return tcp_consumed(t, n);
}

static long tcp_recv_user(struct socket *s, struct sockbuf *u, long n, long flags)
{
    struct tcb *t = tcb(s);
    if (!t) return 0;
    long ok = tcp_readable(t);
    if (ok != 1) return ok;
    if (n > t->rlen) n = t->rlen;
    if (sock_ring_copy(u, tcp_rbuf(t), tcp_bufsize(t), t->rhead, n, 1) < 0) return -EFAULT;
    return flags & MSG_PEEK ? n : tcp_consumed(t, n);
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
        if (!t->nchild) return 0;
        long n = count_slots();
        for (long i = 0; i < n; i++)
            if (owner_of(i) == (long)&s->wait.lock && slots[i].t->parent == t && slots[i].t->state >= ESTAB) return POLLIN;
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
        long n = count_slots();
        for (long i = 0; i < n; i++) {
            if (owner_of(i) != (long)&s->wait.lock) continue;
            struct tcb *c = slots[i].t;
            if (c && c->parent == t) { tcp_reset(c); c->parent = 0; tcb_free(c); }
        }
        tcb_free(t);
    } else if (t->state == CLOSED || t->state == SYN_SENT) tcb_free(t);
    else if (t->rlen > 0) { tcp_reset(t); tcb_free(t); }   /* unread data: abort, as RFC 2525 says */
    else if (s->linger == 1) { tcp_reset(t); tcb_free(t); }   /* SO_LINGER with 0 s: abort, a RST */
    else {
        tcp_fin(t);
        if (t->state == FIN_WAIT2) tcp_expiry(t, TCP_FW2_MS);
        tcp_publish(t, &slots[t->slot].orphan);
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

