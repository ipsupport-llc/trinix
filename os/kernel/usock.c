/* usock.c - unix-domain sockets, AF_UNIX (docs/NET.md "Unix-domain
 * sockets"): a family like inet4 (struct sockops), but in the kernel
 * image, registered at boot by net_init.
 *
 * Every socket has a pcb here and receives into a ring of its own
 * (net.unix.bufsize trytes, frames taken when it is needed). A stream
 * connection is two pcbs pointing at each other; the data written on
 * one goes into the other's ring. Data is trytes, as in a pipe: the
 * core does not take it mod 256 (sockops.trytes).
 *
 * Names: bind() makes a socket node (T_SOCK) and keeps it referenced
 * while the socket is bound; connect() and sendto() find the bound pcb
 * by that in-core inode, so a node unlinked and made again is a new
 * name. A connect() puts a new pcb, already connected, on the
 * listener's queue; accept() gives it the struct socket the core made.
 *
 * The restart model: an operation that must wait returns -EAGAIN and
 * the core sleeps on its own socket, so whoever changes things wakes
 * the socket that waits: data written wakes the reader, data read
 * wakes the writer (the peer), a connect wakes the listener, a close
 * or shutdown wakes the peer and the queued clients. A pcb in a listen
 * queue has no socket yet: nothing to wake there. */
#include "kernel.h"
#include "net.h"

#define UQ 64                                   /* datagrams queued at most */
enum { US_NEW, US_LISTEN, US_CONN };

struct upcb {
    int used, type, state;
    struct socket *sock;                        /* 0 while in a listen queue */
    struct upcb *peer;                          /* stream: the other end; datagram: connect()'s */
    int peergone;                               /* stream: the peer closed */
    struct inode *ip;                           /* bound: the node, held */
    char path[SUN_PATH + 1];                    /* bound: the name as given */
    long plen;
    char *buf;                                  /* the receive ring: cap trytes */
    long nframes, cap, head, len;
    struct upcb *listener, *qnext, *qhead;      /* a listen queue, in order */
    int nq, backlog;
    long dq[UQ][2];                             /* datagrams: the sender's name length, the data length */
    int dhead, dn;
    long pid, uid, gid;                         /* the peer's, at connect() or socketpair() */
};

static struct ktab upcbs = { sizeof(struct upcb), 3 };   /* a few to a frame: chunks of 3 */
long unix_bufsize = 19683;                      /* net.unix.bufsize */
static struct sockops ops;

static struct upcb *pcb(struct socket *s) { return (struct upcb *)s->pcb; }

static struct upcb *pcb_new(int type)
{
    for (long i = 0; ; i++) {
        if (i >= ktab_len(&upcbs) && ktab_grow(&upcbs) < 0) return 0;
        struct upcb *u = (struct upcb *)ktab_at(&upcbs, i);
        if (!u->used) {
            kmemset((char *)u, 0, sizeof(struct upcb));
            u->used = 1;
            u->type = type;
            return u;
        }
    }
}

/* the ring, taken when the socket first needs it */
static int ring(struct upcb *u)
{
    if (u->buf) return 0;
    long n = (unix_bufsize + PAGE - 1) / PAGE;
    u->buf = frames_alloc((int)n);
    if (!u->buf) return -ENOBUFS;
    u->nframes = n;
    u->cap = unix_bufsize;
    u->head = u->len = 0;
    return 0;
}

static void wake(struct upcb *u) { if (u && u->sock) sock_wakeup(u->sock); }

static void creds_of_cur(struct upcb *u)
{
    u->pid = cur->pid;
    u->uid = cur->uid;
    u->gid = cur->gid;
}

static void pcb_free(struct upcb *u);

/* a stream end goes: the peer reads what is left, then end of file */
static void unlink_peer(struct upcb *u)
{
    struct upcb *p = u->peer;
    u->peer = 0;
    if (!p) return;
    if (u->type == SOCK_STREAM) {
        p->peer = 0;
        p->peergone = 1;
        if (!p->sock && !p->listener) pcb_free(p);   /* nobody holds it any more */
        else wake(p);
    }
}

static void pcb_free(struct upcb *u)
{
    if (u->buf) frames_release(u->buf, u->nframes);
    if (u->ip) iput(u->ip);
    u->buf = 0;
    u->ip = 0;
    u->used = 0;
}

/* ---- names ---- */

/* a sockaddr_un: the path in it (NUL-terminated in p), or an error */
static int sun_path(char *a, long alen, char *p)
{
    long off = sizeof(int), n = alen - off;     /* sa_family_t is an int */
    if (alen < off) return -EAFNOSUPPORT;
    int family;
    kmemcpy(&family, a, sizeof family);
    if (family != AF_UNIX) return -EAFNOSUPPORT;
    if (n > SUN_PATH) n = SUN_PATH;
    long k = 0;
    while (k < n && a[off + k]) { p[k] = a[off + k]; k++; }
    p[k] = 0;
    return k ? 0 : -EINVAL;
}

static void sun_put(char *a, long *alen, char *path, long plen)
{
    int family = AF_UNIX;
    kmemcpy(a, &family, sizeof family);
    long off = sizeof(int);
    for (long i = 0; i < plen; i++) a[off + i] = path[i];
    a[off + plen] = 0;
    *alen = off + plen + (plen ? 1 : 0);
}

/* the bound pcb behind the node at path (held ip compared), or 0 */
static struct upcb *bound_at(char *path, int type, int *err)
{
    struct inode *ip = namei(path);
    if (!ip) { *err = -namei_err; return 0; }
    if (ip->type != T_SOCK) { iput(ip); *err = -ECONNREFUSED; return 0; }
    if (!permitted(ip, 2)) { iput(ip); *err = -EACCES; return 0; }
    struct upcb *found = 0;
    for (long i = 0; i < ktab_len(&upcbs) && !found; i++) {
        struct upcb *u = (struct upcb *)ktab_at(&upcbs, i);
        if (u->used && u->ip == ip && u->sock) found = u;
    }
    iput(ip);
    if (!found) { *err = -ECONNREFUSED; return 0; }
    if (found->type != type) { *err = -EPROTOTYPE; return 0; }
    return found;
}

static int us_bind(struct socket *s, char *a, long alen)
{
    struct upcb *u = pcb(s);
    char path[SUN_PATH + 1];
    int err = sun_path(a, alen, path);
    if (err) return err;
    if (u->ip || u->state != US_NEW) return -EINVAL;
    struct inode *ip = kcreate_node(path, T_SOCK, 0777, &err);
    if (!ip) return err == -EEXIST ? -EADDRINUSE : err;
    u->ip = ip;                                  /* held while bound */
    u->plen = kstrlen(path);
    kmemcpy(u->path, path, u->plen + 1);
    return 0;
}

/* ---- the family ---- */

static int us_create(struct socket *s)
{
    if (s->type != SOCK_STREAM && s->type != SOCK_DGRAM) return -EPROTOTYPE;
    if (s->proto) return -EPROTONOSUPPORT;
    struct upcb *u = pcb_new(s->type);
    if (!u) return -ENOBUFS;
    u->sock = s;
    s->pcb = u;
    if (s->type == SOCK_DGRAM && ring(u) < 0) { u->used = 0; return -ENOBUFS; }
    return 0;
}

static int us_connect(struct socket *s, char *a, long alen)
{
    struct upcb *u = pcb(s), *l;
    char path[SUN_PATH + 1];
    int err = sun_path(a, alen, path);
    if (err) return err;
    if (!(l = bound_at(path, s->type, &err))) return err;
    if (s->type == SOCK_DGRAM) {                 /* only the default destination */
        u->peer = l;
        creds_of_cur(u);
        return 0;
    }
    if (u->state == US_LISTEN) return -EINVAL;
    if (u->state == US_CONN || u->peergone) return -EISCONN;
    if (l->state != US_LISTEN || l->nq >= l->backlog) return -ECONNREFUSED;   /* as BSD */
    struct upcb *n = pcb_new(SOCK_STREAM);       /* the server's end, for accept() */
    if (!n) return -ENOBUFS;
    if (ring(n) < 0 || ring(u) < 0) { pcb_free(n); return -ENOBUFS; }
    n->state = u->state = US_CONN;
    n->peer = u;
    u->peer = n;
    n->listener = l;
    if (l->ip) { n->plen = l->plen; kmemcpy(n->path, l->path, l->plen + 1); }
    creds_of_cur(n);                             /* the server sees the client's */
    u->pid = l->pid;                             /* the client sees the listener's */
    u->uid = l->uid;
    u->gid = l->gid;
    struct upcb **q = &l->qhead;
    while (*q) q = &(*q)->qnext;
    *q = n;
    l->nq++;
    wake(l);
    return 0;
}

static int us_listen(struct socket *s, int backlog)
{
    struct upcb *u = pcb(s);
    if (s->type != SOCK_STREAM) return -EOPNOTSUPP;
    if (!u->ip) return -EINVAL;                  /* no name to connect to */
    if (u->state == US_CONN) return -EINVAL;
    u->state = US_LISTEN;
    u->backlog = backlog < 1 ? 1 : backlog;
    creds_of_cur(u);                             /* what clients see as their peer */
    return 0;
}

static int us_accept(struct socket *s, struct socket *ns)
{
    struct upcb *l = pcb(s);
    if (l->state != US_LISTEN) return -EINVAL;
    struct upcb *n = l->qhead;
    if (!n) return -EAGAIN;
    l->qhead = n->qnext;
    l->nq--;
    n->qnext = 0;
    n->listener = 0;
    n->sock = ns;
    ns->pcb = n;
    return 0;
}

/* buf into u's ring */
static void put(struct upcb *u, u8 *buf, long n)
{
    for (long i = 0; i < n; i++) u->buf[(u->head + u->len + i) % u->cap] = (char)buf[i];
    u->len += n;
}

static long us_send(struct socket *s, u8 *buf, long n, char *a, long alen)
{
    struct upcb *u = pcb(s), *t;
    int err;
    if (s->type == SOCK_STREAM) {
        if (a) return u->state == US_CONN || u->peergone ? -EISCONN : -EOPNOTSUPP;
        if (u->peergone) return -EPIPE;
        if (u->state != US_CONN || !(t = u->peer)) return -ENOTCONN;
        if (t->sock && t->sock->rdshut) return -EPIPE;
        long room = t->cap - t->len;
        if (room <= 0) return -EAGAIN;
        if (n > room) n = room;
        put(t, buf, n);
        wake(t);
        return n;
    }
    /* a datagram: to the address, or to connect()'s peer */
    char path[SUN_PATH + 1];
    if (a) {
        if ((err = sun_path(a, alen, path)) < 0) return err;
        if (!(t = bound_at(path, SOCK_DGRAM, &err))) return err;
    } else if (!(t = u->peer)) return -ENOTCONN;
    if (!t->used || !t->sock) { u->peer = 0; return -ECONNREFUSED; }
    long need = u->plen + n;
    if (need > t->cap) return -EMSGSIZE;
    if (t->dn == UQ || t->cap - t->len < need)
        return t->peer == u && u->peer == t ? -EAGAIN : -ENOBUFS;   /* a pair waits, others as BSD */
    for (long i = 0; i < u->plen; i++) t->buf[(t->head + t->len + i) % t->cap] = u->path[i];
    t->len += u->plen;
    put(t, buf, n);
    int k = (t->dhead + t->dn) % UQ;
    t->dq[k][0] = u->plen;
    t->dq[k][1] = n;
    t->dn++;
    wake(t);
    return n;
}

static long us_recv(struct socket *s, u8 *buf, long n, char *a, long *alen, long flags)
{
    struct upcb *u = pcb(s);
    int peek = (flags & MSG_PEEK) != 0;
    if (s->type == SOCK_STREAM) {
        if (u->state == US_LISTEN) return -ENOTCONN;
        if (!u->len) {
            if (u->peergone || (u->peer && u->peer->sock && u->peer->sock->wrshut)) return 0;
            if (u->state != US_CONN) return u->state == US_NEW ? -ENOTCONN : 0;
            return -EAGAIN;
        }
        if (n > u->len) n = u->len;
        for (long i = 0; i < n; i++) buf[i] = (u8)u->buf[(u->head + i) % u->cap];
        if (!peek) {
            u->head = (u->head + n) % u->cap;
            u->len -= n;
            wake(u->peer);
        }
        return n;
    }
    if (!u->dn) return -EAGAIN;
    long pl = u->dq[u->dhead][0], dl = u->dq[u->dhead][1];
    char from[SUN_PATH + 1];
    for (long i = 0; i < pl; i++) from[i] = u->buf[(u->head + i) % u->cap];
    long k = dl < n ? dl : n;                    /* the rest of a long datagram is dropped */
    for (long i = 0; i < k; i++) buf[i] = (u8)u->buf[(u->head + pl + i) % u->cap];
    if (pl) sun_put(a, alen, from, pl);
    if (!peek) {
        u->head = (u->head + pl + dl) % u->cap;
        u->len -= pl + dl;
        u->dhead = (u->dhead + 1) % UQ;
        u->dn--;
        if (u->peer && u->peer->peer == u) wake(u->peer);
    }
    return k;
}

static long us_poll(struct socket *s)
{
    struct upcb *u = pcb(s);
    long r = 0;
    if (s->type == SOCK_DGRAM) {
        if (u->dn) r |= POLLIN;
        struct upcb *t = u->peer;
        if (!t || (t->dn < UQ && t->cap - t->len >= u->plen + 1)) r |= POLLOUT;
        return r;
    }
    if (u->state == US_LISTEN) return u->qhead ? POLLIN : 0;
    if (u->len || u->peergone || (u->peer && u->peer->sock && u->peer->sock->wrshut)) r |= POLLIN;
    if (u->peergone) r |= POLLHUP | POLLOUT;
    else if (u->state == US_CONN && u->peer && u->peer->cap > u->peer->len) r |= POLLOUT;
    return r;
}

static int us_shutdown(struct socket *s, int how)
{
    (void)how;
    wake(pcb(s)->peer);                          /* the core set rdshut/wrshut */
    return 0;
}

static void us_close(struct socket *s)
{
    struct upcb *u = pcb(s);
    s->pcb = 0;
    if (!u) return;
    u->sock = 0;
    if (u->state == US_LISTEN) {                 /* queued clients: refused, end of file */
        while (u->qhead) {
            struct upcb *n = u->qhead;
            u->qhead = n->qnext;
            n->listener = 0;
            struct upcb *c = n->peer;
            n->peer = 0;
            if (c) { c->peer = 0; c->peergone = 1; wake(c); }
            pcb_free(n);
        }
    }
    if (u->type == SOCK_DGRAM) {                 /* others connected to it: refused from now on */
        for (long i = 0; i < ktab_len(&upcbs); i++) {
            struct upcb *o = (struct upcb *)ktab_at(&upcbs, i);
            if (o->used && o->peer == u) { o->peer = 0; wake(o); }
        }
        u->peer = 0;
    } else unlink_peer(u);
    pcb_free(u);
}

static int us_getname(struct socket *s, char *a, long *alen, int peer)
{
    struct upcb *u = pcb(s), *p = u;
    if (peer) {
        p = u->peer;
        if (!p) return -ENOTCONN;
    }
    sun_put(a, alen, p->path, p->plen);
    return 0;
}

static int us_getopt(struct socket *s, long level, long name, long *v, long *n)
{
    struct upcb *u = pcb(s);
    if (level != SOL_SOCKET_ || name != SO_PEERCRED_) return -ENOPROTOOPT;
    if (!u->peer && !u->peergone) return -ENOTCONN;
    v[0] = u->pid;
    v[1] = u->uid;
    v[2] = u->gid;
    *n = 3;
    return 0;
}

/* socketpair(): two sockets, connected */
static int us_pair(struct socket *a, struct socket *b)
{
    struct upcb *x = pcb(a), *y = pcb(b);
    if (ring(x) < 0 || ring(y) < 0) return -ENOBUFS;
    x->peer = y;
    y->peer = x;
    x->state = y->state = US_CONN;
    creds_of_cur(x);
    creds_of_cur(y);
    return 0;
}

void unix_init(void)
{
    ops.trytes = 1;
    ops.create = us_create;
    ops.bind = us_bind;
    ops.connect = us_connect;
    ops.listen = us_listen;
    ops.accept = us_accept;
    ops.send = us_send;
    ops.recv = us_recv;
    ops.poll = us_poll;
    ops.shutdown = us_shutdown;
    ops.close = us_close;
    ops.getname = us_getname;
    ops.getopt = us_getopt;
    ops.pair = us_pair;
    net_register_family(AF_UNIX, &ops);
}
