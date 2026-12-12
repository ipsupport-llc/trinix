/* net.c - the network core: devices, ethertype dispatch, sockets
 * (docs/NET.md "The kernel side"; net.h is the interface).
 *
 * Protocol stacks register with the core as modules. A driver registers a
 * netdev and calls net_rx for each frame; net_rx hands the frame to the
 * family that registered its ethertype. Socket system calls come in as
 * one call, socketcall(n, args), as on Linux/i386; the core keeps the
 * file and the waiting, and the family's sockops do the rest.
 *
 * Blocking follows the kernel's rule: an operation that cannot finish
 * returns -EAGAIN, the core sleeps on the socket (sleep_on re-executes
 * the TRAP), and the family calls sock_wakeup when things change.
 */
#include "kernel.h"
#include "net.h"

static struct family { int family; struct sockops *ops; } fams[NFAMILY];
/* One directory frame holds 512 chunks on byte machines. Four pages
 * per chunk cover the full descriptor limit even with 96-byte sockets. */
static struct ktab socks = { sizeof(struct socket), 4 };   /* grows (ktab.c); a file holds each */
/* A burst of 512 connects before the first accept otherwise leaves
 * 384 clients waiting for SYN retransmission. No slots are preallocated. */
long somaxconn = 512;                                 /* net.core.somaxconn */
long tcp_max_conns = TCP_DEFAULT_CONNS;               /* net.inet4.tcp.max_conns: inet4.ko reads it */
long tcp_conns;                                       /* net.inet4.tcp.conns: inet4.ko keeps it */
long ip_forwarding;                                   /* net.inet4.ip.forwarding: inet4.ko reads it */
/* ---- families ---- */

int net_register_family(int family, struct sockops *ops)
{
    NET_HELD("net_register_family");
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].family == family) return -EBUSY;
    for (int i = 0; i < NFAMILY; i++)
        if (!fams[i].ops) { fams[i].family = family; fams[i].ops = ops; return 0; }
    return -ENOBUFS;
}

int net_unregister_family(int family)
{
    NET_HELD("net_unregister_family");
    for (long i = 0; i < ktab_len(&socks); i++) {
        struct socket *s = (struct socket *)ktab_at(&socks, i);
        if (s->used && s->family == family) return -EBUSY;
    }
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].family == family) fams[i].ops = 0;
    return 0;
}

static struct sockops *family_ops(int family)
{
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].family == family) return fams[i].ops;
    return 0;
}

/* A driver has handed over a batch of received frames (one interrupt's
 * worth): the families send what they held back for it, such as TCP's
 * delayed acknowledgements. */
void net_rx_done(void)
{
    NET_HELD("net_rx_done");
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].ops->flush) fams[i].ops->flush();
}

/* Hart 0's timer: poll drivers, then run retransmissions and timeouts. */
void net_tick(void)
{
    net_read();
#if defined(__riscv) && !defined(__trinix_archcheck__)
    rv_random_report();
#endif
    netdev_links();
    struct unlocked u;
    net_begin_batch(&u);
    lo_drain();
    netdev_poll();
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].ops->tick) fams[i].ops->tick();
    if (lo_pending()) net_flush();
    net_end_batch(&u);
}

/* ---- sockets ---- */

struct socket *sock_new(int family, int type, int proto)
{
    struct sockops *ops = family_ops(family);
    if (!ops) return 0;
    for (long i = 0; ; i++) {
        if (i >= ktab_len(&socks) && ktab_grow(&socks) < 0) return 0;
        struct socket *s = (struct socket *)ktab_at(&socks, i);
        if (!s->used) {
            /* The wait channel and its lock live as long as the slot. */
            kmemset((char *)s + sizeof s->wait, 0, sizeof *s - sizeof s->wait);
            s->used = 1;
            s->family = family;
            s->type = type;
            s->jid = cur->jid;
            s->proto = proto;
            s->ops = ops;
            return s;
        }
    }
}

void sock_free(struct socket *s) { s->used = 0; }

void sock_lock(struct socket *s) { net_take(&s->wait.lock, NET_SOCKET); }
void sock_unlock(struct socket *s) { net_drop(&s->wait.lock); }

void sock_wakeup(struct socket *s)
{
    if (s->family == AF_UNIX) wakeup((long)s);
    else { s->events++; net_wake(&s->wait); }
}

int sock_chans(struct file *f, long *c) { c[0] = (long)f->sock; return 1; }   /* poll's wait */

static struct socket *getsock(long fd, int *err)
{
    struct file *f = fd_get(cur->tg, fd);
    *err = !f ? -EBADF : f->type != FD_SOCKET ? -ENOTSOCK : 0;
    return *err ? 0 : f->sock;
}

static long sock_fd(struct socket *s)
{
    struct file *f = file_alloc();
    if (!f) return -ENFILE;
    f->type = FD_SOCKET;
    f->readable = f->writable = 1;
    f->sock = s;
    long fd = fdalloc(f);
    if (fd < 0) { f->sock = 0; f->type = FD_NONE; file_close(f); }
    return fd;
}

/* undo sock_fd: the descriptor and its file (socketpair's failures) */
static void unfd(long fd)
{
    struct file *f = fd_get(cur->tg, fd);
    fd_clear(cur->tg, fd);
    if (f) file_close(f);
}

static int getaddr(long va, long alen, char *a)
{
    if (alen < 3 || alen > SOCKADDR_MAX) return -EINVAL;
    return copyin(cur, a, va, alen) < 0 ? -EFAULT : 0;
}

/* the family's queued work (the loopback) goes out at the end of a call */
void net_flush(void)
{
    NET_HELD("flush_all");
    /* a family's flush may queue more on lo (TCP's held-back ACK of
     * what lo just delivered): that goes too, a few rounds at most */
    for (int round = 0; round < 4; round++) {
        lo_drain();
        for (int i = 0; i < NFAMILY; i++)
            if (fams[i].ops && fams[i].ops->flush) fams[i].ops->flush();
        if (!lo_pending()) break;
    }
}

long sock_read(struct file *f, long va, long n)
{
    return sock_recv(f->sock, va, n, 0, 0, 0);
}

long sock_write(struct file *f, long va, long n)
{
    return sock_send(f->sock, va, n, 0, 0);
}

void sock_close_now(struct socket *s)
{
    /* a thread asleep in a call on it (another thread closed the
     * descriptor) holds no reference: woken, its call starts again and
     * finds the descriptor gone, instead of sleeping for ever */
    sock_wakeup(s);
    s->closing = 0;
    if (s->ops->close) s->ops->close(s);
    sock_free(s);
}

void sock_close(struct file *f)
{
    struct socket *s = f->sock;
    f->sock = 0;
    if (!s) return;
    if (s->busy) { s->closing = 1; return; }
    int local = s->family == AF_UNIX;
    if (!local) { net_read(); sock_lock(s); }
    sock_close_now(s);
    if (local) return;
    sock_unlock(s);
    net_flush();
    net_leave();
}

long sock_poll(struct file *f, long events)
{
    struct socket *s = f->sock;
    if (s->family != AF_UNIX) { net_read(); sock_lock(s); }
    long r = s->ops->poll ? s->ops->poll(s) : 0;
    if (s->rdshut && (events & POLLIN)) r = r | POLLIN;
    if (s->family != AF_UNIX) { sock_unlock(s); net_unlock(); }
    return r;
}

static long do_ioctl(struct file *f, long req, long va)
{
    struct socket *s = f->sock;
    struct ifreq ifr;
    struct netdev *d;
    long v;
    if (req == FIONBIO) {
        if (copyin(cur, (char *)&v, va, sizeof v) < 0) return -EFAULT;
        s->nonblock = v != 0;
        return 0;
    }
    if (req < SIOCGIFNAME || req > SIOCGIFSTATS || (req > SIOCGIFINDEX && req != SIOCGIFSTATS))
        return s->ops->ioctl ? s->ops->ioctl(s, req, va) : -ENOTTY;
    if (copyin(cur, (char *)&ifr, va, sizeof ifr) < 0) return -EFAULT;
    if (req == SIOCGIFNAME) {
        if (!(d = netdev_get((int)ifr.v[0]))) return -ENODEV;
        safestrcpy(ifr.name, d->name, 16);
    } else {
        d = 0;
        for (int i = 1; i <= NNETDEV; i++)
            if (netdev_get(i) && !kstrcmp(netdev_get(i)->name, ifr.name)) d = netdev_get(i);
        if (!d) return s->ops->ioctl ? s->ops->ioctl(s, req, va) : -ENODEV;
        if (req == SIOCGIFINDEX) ifr.v[0] = d->index;
        else if (req == SIOCGIFFLAGS)
            ifr.v[0] = (d->up ? IFF_UP | (d->nocarrier ? 0 : IFF_RUNNING) : 0) | d->flags;
        else if (req == SIOCSIFFLAGS) {
            if (cur->uid != 0 || jailed()) return -EPERM;
            d->up = (ifr.v[0] & IFF_UP) != 0;
            return 0;
        } else if (req == SIOCGIFMTU) ifr.v[0] = d->mtu;
        else if (req == SIOCGIFHWADDR) for (int i = 0; i < 6; i++) ifr.v[i] = d->mac[i];
        else if (req == SIOCGIFSTATS) {
            ifr.v[0] = d->rx_packets; ifr.v[1] = d->rx_bytes; ifr.v[2] = d->rx_dropped;
            ifr.v[3] = d->tx_packets; ifr.v[4] = d->tx_bytes; ifr.v[5] = d->tx_errors;
            ifr.v[6] = d->tx_dropped;
        } else return s->ops->ioctl ? s->ops->ioctl(s, req, va) : -ENOTTY;
    }
    return copyout(cur, va, (char *)&ifr, sizeof ifr) < 0 ? -EFAULT : 0;
}

long sock_ioctl(struct file *f, long req, long va)
{
    net_config();                       /* device ioctls on any family */
    sock_lock(f->sock);
    long r = do_ioctl(f, req, va);
    sock_unlock(f->sock);
    net_leave();
    return r;
}

/* socketcall(n, args): the calls and their arguments as on Linux */
#define SO_SOCKET SOL_SOCKET_

static long socketcall(long call, long *a, struct socket *s)
{
    char addr[SOCKADDR_MAX];
    int err;
    struct socket *ns;
    if (call == 1) {                                  /* socket(family, type, proto) */
        long type = a[1] % SOCK_NONBLOCK;
        if (type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW) return -EPROTOTYPE;
        if (!family_ops((int)a[0])) return -EAFNOSUPPORT;
        if (!(s = sock_new((int)a[0], (int)type, (int)a[2]))) return -ENFILE;
        s->nonblock = a[1] >= SOCK_NONBLOCK;
        if (s->family != AF_UNIX) sock_lock(s);
        if ((err = s->ops->create(s)) < 0) {
            if (s->family != AF_UNIX) sock_unlock(s);
            sock_free(s);
            return err;
        }
        long fd = sock_fd(s);
        if (fd < 0) { s->ops->close(s); sock_free(s); }
        if (s->family != AF_UNIX) sock_unlock(s);
        return fd;
    }
    if (call == 8) {                                  /* socketpair(family, type, proto, sv) */
        long type = a[1] % SOCK_NONBLOCK, fd[2];
        int sv[2];
        struct sockops *ops = family_ops((int)a[0]);
        if (!ops) return -EAFNOSUPPORT;
        if (!ops->pair) return -EOPNOTSUPP;
        if (type != SOCK_STREAM && type != SOCK_DGRAM) return -EPROTOTYPE;
        struct socket *x = sock_new((int)a[0], (int)type, (int)a[2]), *y;
        if (!x) return -ENFILE;
        if ((err = ops->create(x)) < 0) { sock_free(x); return err; }
        if (!(y = sock_new((int)a[0], (int)type, (int)a[2]))) { ops->close(x); sock_free(x); return -ENFILE; }
        if ((err = ops->create(y)) < 0) { sock_free(y); ops->close(x); sock_free(x); return err; }
        if ((err = ops->pair(x, y)) < 0) { ops->close(x); sock_free(x); ops->close(y); sock_free(y); return err; }
        x->nonblock = y->nonblock = a[1] >= SOCK_NONBLOCK;
        fd[0] = sock_fd(x);
        if (fd[0] < 0) { ops->close(x); sock_free(x); ops->close(y); sock_free(y); return fd[0]; }
        fd[1] = sock_fd(y);
        if (fd[1] < 0) { ops->close(y); sock_free(y); unfd(fd[0]); return fd[1]; }
        sv[0] = (int)fd[0];
        sv[1] = (int)fd[1];
        if (copyout(cur, a[3], (char *)sv, sizeof sv) < 0) {
            unfd(fd[0]);
            unfd(fd[1]);
            return -EFAULT;
        }
        return 0;
    }
    switch (call) {
    case 2:                                           /* bind(fd, addr, alen) */
        if ((err = getaddr(a[1], a[2], addr)) < 0) return err;
        return s->ops->bind(s, addr, a[2]);
    case 3: {                                         /* connect(fd, addr, alen) */
        if ((err = getaddr(a[1], a[2], addr)) < 0) return err;
        long r = s->ops->connect(s, addr, a[2]);
        if (r == -EINPROGRESS || r == -EAGAIN) {
            if (s->nonblock) return s->connecting ? -EALREADY : (s->connecting = 1, -EINPROGRESS);
            s->connecting = 1;
            return sock_block(s, 0);
        }
        s->connecting = 0;
        return r;
    }
    case 4:                                           /* listen(fd, backlog): at most somaxconn */
        return s->ops->listen ? s->ops->listen(s, (int)(a[1] > somaxconn ? somaxconn : a[1])) : -EOPNOTSUPP;
    case 5: {                                         /* accept(fd, addr, alenp) */
        if (!s->ops->accept) return -EOPNOTSUPP;
        if (!(ns = sock_new(s->family, s->type, s->proto))) return -ENFILE;
        long r = s->ops->accept(s, ns);
        if (r == -EAGAIN) { sock_free(ns); return sock_block(s, s->rcvtimeo); }
        if (r < 0) { sock_free(ns); return r; }
        int inet = s->family != AF_UNIX;
        if (inet) { sock_unlock(s); sock_lock(ns); }
        long fd = sock_fd(ns);
        if (fd < 0) { ns->ops->close(ns); sock_free(ns); }
        long alen = 0;
        if (fd >= 0 && a[1] && ns->ops->getname(ns, addr, &alen, 1) == 0) sock_putaddr(a[1], a[2], addr, alen);
        if (inet) { sock_unlock(ns); sock_lock(s); }
        return fd;
    }
    case 6: case 7: {                                 /* getsockname, getpeername */
        long alen = 0;
        if ((err = s->ops->getname(s, addr, &alen, call == 7)) < 0) return err;
        return sock_putaddr(a[1], a[2], addr, alen);
    }
    case 11: {                                        /* sendto(fd, buf, n, flags, addr, alen) */
        long alen = a[4] ? a[5] : 0;
        if (alen && (err = getaddr(a[4], alen, addr)) < 0) return err;
        if (a[2] < 0) return -EINVAL;
        return sock_send(s, a[1], a[2], alen ? addr : 0, alen);
    }
    case 12:                                          /* recvfrom(fd, buf, n, flags, addr, alenp) */
        if (a[2] < 0) return -EINVAL;
        return sock_recv(s, a[1], a[2], a[3], a[4], a[5]);
    case 13:                                          /* shutdown(fd, how) */
        if (a[1] < 0 || a[1] > 2) return -EINVAL;
        if (a[1] != 1) s->rdshut = 1;
        if (a[1] != 0) s->wrshut = 1;
        if (s->ops->shutdown) s->ops->shutdown(s, (int)a[1]);
        sock_wakeup(s);
        return 0;
    case 14: {                                        /* setsockopt(fd, level, name, &long, len): libc's form */
        long v = 0;
        if (a[3] && copyin(cur, (char *)&v, a[3], sizeof v) < 0) return -EFAULT;
        /* the socket's own options; the family may want some of them too */
        int own = a[1] == SO_SOCKET;
        if (own) switch (a[2]) {
            case SO_RCVTIMEO_: if (v < 0) return -EDOM; s->rcvtimeo = v; return 0;
            case SO_SNDTIMEO_: if (v < 0) return -EDOM; s->sndtimeo = v; return 0;
            case SO_REUSEADDR_: s->reuseaddr = v != 0; return 0;
            case SO_BROADCAST_: s->broadcast = v != 0; return 0;
            case SO_LINGER_: s->linger = v < 0 ? 0 : v + 1; break;
            case SO_SNDBUF_: case SO_RCVBUF_: if (v <= 0) return -EINVAL; break;
            case SO_KEEPALIVE_: break;
            default: own = 0;
        }
        long r = s->ops->setopt ? s->ops->setopt(s, a[1], a[2], v) : -ENOPROTOOPT;
        /* the buffers' sizes are the family's, fixed: a request is taken
         * and getsockopt says what there is (POSIX lets it adjust) */
        return own && r == -ENOPROTOOPT ? 0 : r;
    }
    case 15: {                                        /* getsockopt(fd, level, name, val, lenp): longs */
        long v[4], n = 0, room;
        err = s->ops->getopt ? s->ops->getopt(s, a[1], a[2], v, &n) : -ENOPROTOOPT;
        if (err == -ENOPROTOOPT && a[1] == SO_SOCKET) {
            n = 1;
            err = 0;
            switch (a[2]) {
            case SO_TYPE_: v[0] = s->type; break;
            case SO_ERROR_: v[0] = 0; break;
            case SO_REUSEADDR_: v[0] = s->reuseaddr; break;
            case SO_BROADCAST_: v[0] = s->broadcast; break;
            case SO_LINGER_: v[0] = s->linger - 1; break;
            case SO_RCVTIMEO_: v[0] = s->rcvtimeo; break;
            case SO_SNDTIMEO_: v[0] = s->sndtimeo; break;
            case SO_KEEPALIVE_: case SO_ACCEPTCONN_: v[0] = 0; break;
            default: err = -ENOPROTOOPT;
            }
        }
        if (err < 0) return err;
        if (copyin(cur, (char *)&room, a[4], sizeof room) < 0) return -EFAULT;
        long len = n * WORD;                          /* struct ucred: pid_t, uid_t, gid_t are longs */
        if (room < len) return -EINVAL;
        if (copyout(cur, a[3], (char *)v, len) < 0 || copyout(cur, a[4], (char *)&len, sizeof len) < 0) return -EFAULT;
        return 0;
    }
    }
    return -EINVAL;
}

long sys_socketcall(long call, long va)
{
    long a[6];
    struct socket *s = 0;
    int err;
    if (copyin(cur, (char *)a, va, sizeof a) < 0) return -EFAULT;
    if (call != 1 && call != 8 && !(s = getsock(a[0], &err))) return err;
    /* A named local datagram may have to look up a pathname.
     * fs_enter can sleep, so resolve the fd again afterwards. */
    if (call == 11 && a[4] && s->family == AF_UNIX && fs_serial) {
        fs_enter();
        s = getsock(a[0], &err);
        long result = s ? socketcall(call, a, s) : err;
        fs_leave();
        return result;
    }
    if (call == 11 || call == 12) return socketcall(call, a, s);  /* netio.c takes the locks */
    int local = (s ? s->family : (int)a[0]) == AF_UNIX;
    if (!local) { net_read(); if (s) sock_lock(s); }
    long r = socketcall(call, a, s);
    if (local) return r;
    if (s) sock_unlock(s);
    net_flush();
    net_leave();
    return r;
}
