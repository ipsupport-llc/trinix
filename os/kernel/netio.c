/* Socket data transfer and restart (net.c). */
#include "kernel.h"
#include "net.h"

#define COPY_PAGES 33
#define COPY_MAX ((COPY_PAGES - 1) * PAGE)
struct sockbuf {
    long pa[COPY_PAGES], count, valid;
};

/* Under the BKL, fault in pages and pin the accessible prefix. A
 * short read or write may never touch the page that failed. */
static void pin(struct sockbuf *u, long va, long n, int out)
{
    u->valid = u->count = 0;
    if (n > COPY_MAX) panic("socket pin");
    while (u->valid < n) {
        long pa = va2pa(cur, va + u->valid, out);
        if (pa < 0) break;
        frame_ref(pa / PAGE);
        cur->tg->pinned++;
        u->pa[u->count++] = pa;
        u->valid += PAGE - pa % PAGE;
    }
}

long sock_ring_copy(struct sockbuf *u, u8 *ring, long cap, long at, long n, int out)
{
    if (n > u->valid) return -EFAULT;
    for (long done = 0, i = 0; done < n; i++) {
        long k = PAGE - u->pa[i] % PAGE, pos = (at + done) % cap;
        if (k > n - done) k = n - done;
        char *up = P2V(u->pa[i]);
        long first = k < cap - pos ? k : cap - pos;
        if (out) {
            kmemcpy(up, ring + pos, first);
            if (first < k) kmemcpy(up + first, ring, k - first);
        } else {
            kmemcpy(ring + pos, up, first);
            if (first < k) kmemcpy(ring, up + first, k - first);
        }
        done += k;
    }
    return 0;
}

/* block on s until the family wakes it (or the timeout passes) */
long sock_block(struct socket *s, long timeo)
{
    if (s->nonblock) return -EAGAIN;
    if (restarted && cur->timedout) return -EAGAIN;
    if (timeo > 0 && !cur->wake) cur->wake = clock_ms() + timeo;
    int locked = s->family != AF_UNIX;
    if (locked) { sock_unlock(s); net_unlock(); }
    sleep_on((long)s);
    if (locked) { net_read(); sock_lock(s); }
    return 0;
}

/* give an address back: *alenva says how much room there is */
int sock_putaddr(long va, long alenva, char *a, long alen)
{
    long room;
    if (!va || !alenva) return 0;
    if (copyin(cur, (char *)&room, alenva, sizeof room) < 0) return -EFAULT;
    if (room > alen) room = alen;
    if (room > 0 && copyout(cur, va, a, room) < 0) return -EFAULT;
    return copyout(cur, alenva, (char *)&alen, sizeof alen) < 0 ? -EFAULT : 0;
}

/* One operation on pinned pages. Nothing here can refer to cur,
 * the descriptor or any other state protected by the BKL. */
static long transfer(struct socket *s, struct sockbuf *u, long n, int out,
                     long flags, char *a, long *alen)
{
    if (ncpu > 1 && bkl_owner == arch_hartid() + 1) panic("socket I/O under BKL");
    net_assert(&s->wait.lock);
    struct sockops *ops = s->ops;
    u8 *buf = ops->dgbuf[arch_hartid()];
    int stream = s->type == SOCK_STREAM;
    if (out) {
        if (s->rdshut) return 0;
        if (stream && ops->recv_user) return ops->recv_user(s, u, n, flags);
        long r = ops->recv(s, buf, n, a, alen, flags);
        if (r <= 0) return r;
        /* MSG_TRUNC may return the length of the whole datagram. */
        return sock_ring_copy(u, buf, n, 0, r < n ? r : n, 1) < 0 ? -EFAULT : r;
    }
    if (s->wrshut) return -EPIPE;
    if (!n) return 0;
    if (stream && ops->send_user && !a) return ops->send_user(s, u, n);
    if (sock_ring_copy(u, buf, n, 0, n, 0) < 0) return -EFAULT;
#ifndef NET_BYTES
    for (long i = 0; i < n; i++) {
        long b = buf[i] % 256;          /* a tryte can hold more than a byte */
        buf[i] = (u8)(b < 0 ? b + 256 : b);
    }
#endif
    return ops->send(s, buf, n, a, *alen);
}

/* The call owns one busy reference while the BKL is away. A close
 * removes the fd immediately but cannot recycle the socket or unload
 * the family until the last call finishes. */
static long socket_io(struct socket *s, long va, long n, int out, long flags,
                      char *a, long *alen)
{
    int stream = s->type == SOCK_STREAM;
    long cap = s->ops->dgmax, done = 0;
    if (stream) {
        if (out ? s->ops->recv_user != 0 : s->ops->send_user && !a) cap = COPY_MAX;
        else if (cap > NET_SOCKBUF) cap = NET_SOCKBUF;
    } else if (!out && n > cap) return -EMSGSIZE;
    s->busy++;
    long r;
    for (;;) {
        long k = n - done < cap ? n - done : cap;
        struct sockbuf u;
        struct unlocked saved;
        pin(&u, va + done, k, out);
        net_read();
        net_begin_batch(&saved);
        sock_lock(s);
        r = transfer(s, &u, k, out, flags, a, alen);
        long events = s->events;
        sock_unlock(s);
        if (lo_pending()) net_flush();
        net_end_batch(&saved);
        while (u.count) { frame_unref(u.pa[--u.count] / PAGE); cur->tg->pinned--; }
        if (s->closing) {
            if (r == -EAGAIN) r = -EBADF;
            break;
        }
        if (r == -EAGAIN && !done && !s->nonblock) {
            /* Reacquiring the BKL can itself have drained a wakeup.
             * Retry if any event came after the failed attempt. Hold
             * the BKL from this check through publication of sleep. */
            net_read();
            sock_lock(s);
            int retry = events != s->events;
            if (!retry) r = sock_block(s, out ? s->rcvtimeo : s->sndtimeo);
            sock_unlock(s);
            net_leave();
            if (retry) continue;
        }
        if (out || r <= 0 || r < k || done + r == n) break;
        done += r;
    }
    if (!--s->busy && s->closing) {
        net_read();
        sock_lock(s);
        sock_close_now(s);
        sock_unlock(s);
        net_flush();
        net_leave();
    }
    if (r == -EPIPE) send_sig_self(SIGPIPE);
    return r > 0 ? done + r : done ? done : r;
}

/* AF_UNIX keeps trytes, the BKL and its own staging buffer. */
static u8 sbuf[NET_SOCKBUF];

long sock_send(struct socket *s, long va, long n, char *addr, long alen)
{
    if (s->family != AF_UNIX) return socket_io(s, va, n, 0, 0, addr, &alen);
    if (s->wrshut) { send_sig_self(SIGPIPE); return -EPIPE; }
    long cap = s->type == SOCK_STREAM ? NET_SOCKBUF : PAGE;
    if (s->type != SOCK_STREAM && n > cap) return -EMSGSIZE;
    long done = 0;
    while (done < n) {
        long k = n - done < cap ? n - done : cap;
        if (copyin(cur, (char *)sbuf, va + done, k) < 0) return done ? done : -EFAULT;
        long r = s->ops->send(s, sbuf, k, addr, alen);
        if (r == -EPIPE) send_sig_self(SIGPIPE);
        if (r == -EAGAIN) return done ? done : sock_block(s, s->sndtimeo);
        if (r <= 0) return done ? done : r;
        done += r;
        if (r < k) break;
    }
    return done;
}

long sock_recv(struct socket *s, long va, long n, long flags, long ava, long alenva)
{
    char addr[SOCKADDR_MAX];
    long alen = 0, r;
    if (s->family != AF_UNIX) r = socket_io(s, va, n, 1, flags, addr, &alen);
    else {
        if (s->rdshut) return 0;
        long cap = s->type == SOCK_STREAM ? NET_SOCKBUF : PAGE;
        if (n > cap) n = cap;
        r = s->ops->recv(s, sbuf, n, addr, &alen, flags);
        if (r == -EAGAIN) return sock_block(s, s->rcvtimeo);
        if (r >= 0 && copyout(cur, va, (char *)sbuf, r < n ? r : n) < 0) return -EFAULT;
    }
    if (r >= 0 && alen && sock_putaddr(ava, alenva, addr, alen) < 0) return -EFAULT;
    return r;
}
