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

static struct netdev *devs[NNETDEV + 1];             /* by ifindex, 1.. */
static void (*dev_poll[NNETDEV + 1])(void);
static struct proto { long type; void (*rx)(int, u8 *, long); } protos[NPROTO];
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
static u8 sbuf[NET_SOCKBUF];                          /* data in transit (the big lock holds it) */
static u8 ebuf[NET_MAXFRAME];

/* ---- lo, the loopback device ----
 * A frame sent on lo waits in a queue and comes back in through net_rx
 * at the end of the socket call that sent it (or on the timer), never
 * inside the protocol code that sent it. */
#define NLOOP 64                                     /* room for a burst from a scaled TCP window (1 MiB / 32 KiB, the ACKs) */
#define NLOOP_MIN 16                                 /* if those 2 MiB are not there */
static struct netdev lo;
static struct loframe { long len; u8 data[NET_MAXFRAME]; } lo_min[NLOOP_MIN];
static struct loframe *loq;
static int loh, lon, locap;

static u8 *lo_resv;                                   /* the slot lo_txbuf gave out, 0 none */

/* Where the next frame on lo will wait, for a sender that builds its
 * frame there (TCP's segments): net_xmit of that very pointer queues it
 * without a copy. 0 when the queue is full. Until lo_txdone, any other
 * frame for lo is refused (it would go to the same slot). */
u8 *lo_txbuf(void)
{
    if (lon == locap) return 0;
    lo_resv = loq[(loh + lon) % locap].data;
    return lo_resv;
}

void lo_txdone(void) { lo_resv = 0; }

/* A device that sends out of buffers of its own (the GMAC's DMA ring)
 * may give the next one: a frame built there (TCP's segments, Ethernet
 * header room first) goes out without the driver's copy. Nothing else
 * may be sent on the device until that frame is (it would take the
 * same buffer); 0 when the device has none or its ring is full. */
u8 *net_txbuf(int ifindex)
{
    struct netdev *d = netdev_get(ifindex);
    return d && d->up && d->txbuf ? d->txbuf(d) : 0;
}

static long lo_xmit(struct netdev *d, u8 *frame, long len)
{
    if (lon == locap) return -ENOBUFS;
    struct loframe *f = &loq[(loh + lon) % locap];
    if (frame != f->data) {
        if (lo_resv) return -ENOBUFS;
        kmemcpy(f->data, frame, len);
    }
    lo_resv = 0;
    lon++;
    f->len = len;
    return len;
}

/* Each frame is read where it waits: its slot stays taken (lon counts
 * it) until net_rx is done with it, so what net_rx sends on lo meanwhile
 * goes to other slots. A copy to a buffer of its own cost a pass over
 * every byte that crossed lo. */
static void lo_drain(void)
{
    static int draining;
    if (draining) return;
    draining = 1;
    while (lon > 0) {
        struct loframe *f = &loq[loh];
        net_rx(&lo, f->data, f->len);             /* may queue more: the loop takes them too */
        loh = (loh + 1) % locap;
        lon--;
    }
    draining = 0;
}

void net_init(void)
{
    loq = (struct loframe *)frames_alloc((int)((NLOOP * sizeof *loq + PAGE - 1) / PAGE));
    locap = NLOOP;
    if (!loq) { loq = lo_min; locap = NLOOP_MIN; }
    safestrcpy(lo.name, "lo", 8);
    lo.mtu = NET_MAXFRAME - ETH_HLEN;
    lo.up = 1;
    lo.flags = IFF_LOOPBACK;
    lo.xmit = lo_xmit;
    netdev_register(&lo);
    unix_init();                                      /* AF_UNIX: usock.c */
}

/* ---- devices ---- */

int netdev_register(struct netdev *d)
{
    for (int i = 1; i <= NNETDEV; i++)
        if (!devs[i]) {
            devs[i] = d;
            d->index = i;
            if (!(d->flags & IFF_LOOPBACK))
                kprintf("net: %s registered, mac %02x:%02x:%02x:%02x:%02x:%02x\n", d->name, d->mac[0], d->mac[1],
                        d->mac[2], d->mac[3], d->mac[4], d->mac[5]);
            return i;
        }
    return -ENOBUFS;
}

int netdev_register_polled(struct netdev *d, void (*poll)(void))
{
    int i = netdev_register(d);
    if (i > 0) dev_poll[i] = poll;
    return i;
}

void netdev_unregister(struct netdev *d)
{
    bpf_unregister_netdev(d);
    int i = d->index;
    if (i > 0 && i <= NNETDEV && devs[i] == d) {
        dev_poll[i] = 0;
        devs[i] = 0;
    }
    d->index = 0;
}

struct netdev *netdev_get(int ifindex)
{
    return ifindex > 0 && ifindex <= NNETDEV ? devs[ifindex] : 0;
}

int net_rx_csum, net_rx_wrote;

void net_rx(struct netdev *d, u8 *frame, long len)
{
    if (!d->up) return;
    bpf_tap(d, frame, len, 0);
    if (len < ETH_HLEN) { d->rx_dropped++; return; }
    d->rx_packets++;
    d->rx_bytes += len;
    long type = get16(frame + 12);
    for (int i = 0; i < NPROTO; i++)
        if (protos[i].rx && protos[i].type == type) { protos[i].rx(d->index, frame, len); return; }
    /* Ordinary LAN traffic can use ethertypes we do not implement. */
}

long net_xmit(int ifindex, u8 *frame, long len)
{
    struct netdev *d = netdev_get(ifindex);
    if (!d) return -ENODEV;
    if (!d->up) return -ENETDOWN;
    if (len > d->mtu + ETH_HLEN || len > NET_MAXFRAME) { d->tx_errors++; return -EMSGSIZE; }
    long r = d->xmit(d, frame, len);
    if (r < 0) {
        if (r == -ENOBUFS) d->tx_dropped++;        /* congestion, not a fault */
        else d->tx_errors++;
        return r;
    }
    d->tx_packets++;
    d->tx_bytes += len;
    bpf_tap(d, frame, len, 1);
    return r;
}

long net_send_eth(int ifindex, u8 *dst, long ethertype, u8 *payload, long len)
{
    struct netdev *d = netdev_get(ifindex);
    if (!d) return -ENODEV;
    if (len > d->mtu || len + ETH_HLEN > NET_MAXFRAME) return -EMSGSIZE;
    kmemcpy(ebuf, dst, 6);
    kmemcpy(ebuf + 6, d->mac, 6);
    put16(ebuf + 12, ethertype);
    kmemcpy(ebuf + ETH_HLEN, payload, len);
    len += ETH_HLEN;
    while (len < 60) ebuf[len++] = 0;                 /* the Ethernet minimum */
    return net_xmit(ifindex, ebuf, len);
}

/* as net_send_eth, for a payload with ETH_HLEN bytes free before it and
 * room after it to the Ethernet minimum: the header goes in front, and
 * the payload is not copied */
long net_send_eth_room(int ifindex, u8 *dst, long ethertype, u8 *payload, long len)
{
    struct netdev *d = netdev_get(ifindex);
    if (!d) return -ENODEV;
    if (len > d->mtu || len + ETH_HLEN > NET_MAXFRAME) return -EMSGSIZE;
    u8 *f = payload - ETH_HLEN;
    kmemcpy(f, dst, 6);
    kmemcpy(f + 6, d->mac, 6);
    put16(f + 12, ethertype);
    len += ETH_HLEN;
    while (len < 60) f[len++] = 0;
    return net_xmit(ifindex, f, len);
}

/* ---- families ---- */

int net_register_proto(long ethertype, void (*rx)(int, u8 *, long))
{
    for (int i = 0; i < NPROTO; i++)
        if (protos[i].rx && protos[i].type == ethertype) return -EBUSY;
    for (int i = 0; i < NPROTO; i++)
        if (!protos[i].rx) { protos[i].type = ethertype; protos[i].rx = rx; return 0; }
    return -ENOBUFS;
}

void net_unregister_proto(long ethertype)
{
    for (int i = 0; i < NPROTO; i++)
        if (protos[i].rx && protos[i].type == ethertype) protos[i].rx = 0;
}

int net_register_family(int family, struct sockops *ops)
{
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].family == family) return -EBUSY;
    for (int i = 0; i < NFAMILY; i++)
        if (!fams[i].ops) { fams[i].family = family; fams[i].ops = ops; return 0; }
    return -ENOBUFS;
}

int net_unregister_family(int family)
{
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
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].ops->flush) fams[i].ops->flush();
}

static void flush_all(void);

/* Hart 0's timer: poll drivers, then run retransmissions and timeouts. */
void net_tick(void)
{
    lo_drain();
    for (int i = 1; i <= NNETDEV; i++)
        if (dev_poll[i]) dev_poll[i]();
    for (int i = 0; i < NFAMILY; i++)
        if (fams[i].ops && fams[i].ops->tick) fams[i].ops->tick();
    if (lon) flush_all();                                /* what the ticks queued on lo */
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
            kmemset((char *)s, 0, sizeof(struct socket));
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

void sock_wakeup(struct socket *s) { wakeup((long)s); }

/* the frames under ring[lo, hi): referenced (d 1) or let go (d -1) */
static void ring_frames(u8 *ring, long lo, long hi, int d)
{
    for (long p = V2P(ring + lo) / PAGE; p <= V2P(ring + hi - 1) / PAGE; p++)
        if (d > 0) frame_ref(p); else frame_unref(p);
}

static void ring_span(u8 *ring, long cap, long at, long n, int d)
{
    long k = n < cap - at ? n : cap - at;
    ring_frames(ring, at, at + k, d);
    if (k < n) ring_frames(ring, 0, n - k, d);
}

static void sock_finish_close(struct socket *s);
void sock_close_now(struct socket *s);

long sock_ring_copy(struct socket *s, long va, u8 *ring, long cap, long at, long n, int out)
{
    long uf[SOCK_COPY_PAGES], nu = 0;
    if (n <= 0) return 0;
    if (n > SOCK_COPY_MAX) panic("sock_ring_copy");
    /* under the lock: the user's pages present (a fault, the stack's
     * growth, a copy-on-write break for out), every frame referenced:
     * an munmap or the connection's end meanwhile frees none of them */
    for (long done = 0; done < n; nu++) {
        long pa = va2pa(cur, va + done, out);
        if (pa < 0) {
            while (nu > 0) frame_unref(uf[--nu] / PAGE);
            return -EFAULT;
        }
        frame_ref(pa / PAGE);
        uf[nu] = pa;
        done += PAGE - (va + done) % PAGE;
    }
    ring_span(ring, cap, at, n, 1);
    s->busy++;
    struct unlocked u;
    unlocked_begin(&u);
    for (long done = 0, i = 0; done < n; i++) {
        long k = PAGE - (va + done) % PAGE, pos = (at + done) % cap;
        if (k > n - done) k = n - done;
        char *up = P2V(uf[i]);
        long k1 = k < cap - pos ? k : cap - pos;
        if (out) { kmemcpy(up, ring + pos, k1); if (k1 < k) kmemcpy(up + k1, ring, k - k1); }
        else { kmemcpy(ring + pos, up, k1); if (k1 < k) kmemcpy(ring, up + k1, k - k1); }
        done += k;
    }
    unlocked_end(&u);
    ring_span(ring, cap, at, n, -1);
    while (nu > 0) frame_unref(uf[--nu] / PAGE);
    if (--s->busy == 0 && s->closing) {
        sock_wakeup(s);                           /* a thread waiting for this copy: it finds the fd gone */
        return -EBADF;                            /* the caller clears its state, then sock_close_now */
    }
    return 0;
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

/* block on s until the family wakes it (or the timeout passes) */
static long sock_block(struct socket *s, long timeo)
{
    if (s->nonblock) return -EAGAIN;
    if (restarted && cur->timedout) return -EAGAIN;
    if (timeo > 0 && !cur->wake) cur->wake = clock_ms() + timeo;
    sleep_on((long)s);
    return 0;
}

static int getaddr(long va, long alen, char *a)
{
    if (alen < 3 || alen > SOCKADDR_MAX) return -EINVAL;
    return copyin(cur, a, va, alen) < 0 ? -EFAULT : 0;
}

/* give an address back: *alenva says how much room there is */
static int putaddr(long va, long alenva, char *a, long alen)
{
    long room;
    if (!va || !alenva) return 0;
    if (copyin(cur, (char *)&room, alenva, sizeof room) < 0) return -EFAULT;
    if (room > alen) room = alen;
    if (room > 0 && copyout(cur, va, a, room) < 0) return -EFAULT;
    return copyout(cur, alenva, (char *)&alen, sizeof alen) < 0 ? -EFAULT : 0;
}

static long sock_send(struct socket *s, long va, long n, char *addr, long alen)
{
    if (s->wrshut) { send_sig_self(SIGPIPE); return -EPIPE; }
#ifdef NET_BYTES
    if (s->type == SOCK_STREAM && s->ops->send_user && !addr) {
        long done = 0;
        while (done < n) {
            long r = s->ops->send_user(s, va + done, n - done);
            if (r == -EPIPE) send_sig_self(SIGPIPE);
            if (r == -EAGAIN) return done ? done : sock_block(s, s->sndtimeo);
            if (r <= 0) return done ? done : r;
            done += r;
        }
        return done;
    }
#endif
    long cap = s->type == SOCK_STREAM ? NET_SOCKBUF : PAGE;
    u8 *buf = sbuf;
    if (s->type != SOCK_STREAM) {
        if (s->ops->dgbuf) { buf = s->ops->dgbuf; cap = s->ops->dgmax; }
        if (n > cap) return -EMSGSIZE;
    }
    long done = 0;
    while (done < n) {
        long k = n - done < cap ? n - done : cap;
        if (copyin(cur, (char *)buf, va + done, k) < 0) return done ? done : -EFAULT;
#ifndef NET_BYTES
        for (long i = 0; i < k && !s->ops->trytes; i++) {   /* bytes: the value mod 256; on trivm a */
            long b = buf[i] % 256;                  /* tryte may hold anything, and u8 does */
            buf[i] = (u8)(b < 0 ? b + 256 : b);     /* not wrap at 256 there (AF_UNIX keeps trytes) */
        }
#endif
        long r = s->ops->send(s, buf, k, addr, alen);
        if (r == -EPIPE) send_sig_self(SIGPIPE);
        if (r == -EAGAIN) {
            if (done) return done;
            r = sock_block(s, s->sndtimeo);
            return r;
        }
        if (r <= 0) return done ? done : r;
        done += r;
        if (r < k) break;
    }
    return done;
}

static long sock_recv(struct socket *s, long va, long n, long flags, long ava, long alenva)
{
    char addr[SOCKADDR_MAX];
    long alen = 0;
    long cap = s->type == SOCK_STREAM ? NET_SOCKBUF : PAGE;
    u8 *buf = sbuf;
    if (s->type != SOCK_STREAM && s->ops->dgbuf) {
        buf = s->ops->dgbuf;
        cap = s->ops->dgmax;
    }
    if (s->rdshut) return 0;
#ifdef NET_BYTES
    if (s->type == SOCK_STREAM && s->ops->recv_user && !ava) {
        long r = s->ops->recv_user(s, va, n, flags);
        return r == -EAGAIN ? sock_block(s, s->rcvtimeo) : r;
    }
#endif
    if (n > cap) n = cap;
    long r = s->ops->recv(s, buf, n, addr, &alen, flags);
    if (r == -EAGAIN) return sock_block(s, s->rcvtimeo);
    if (r < 0) return r;
    if (copyout(cur, va, (char *)buf, r < n ? r : n) < 0) return -EFAULT;   /* r > n: MSG_TRUNC's length */
    if (alen && putaddr(ava, alenva, addr, alen) < 0) return -EFAULT;
    return r;
}

/* the family's queued work (the loopback) goes out at the end of a call */
static void flush_all(void)
{
    /* a family's flush may queue more on lo (TCP's held-back ACK of
     * what lo just delivered): that goes too, a few rounds at most */
    for (int round = 0; round < 4; round++) {
        lo_drain();
        for (int i = 0; i < NFAMILY; i++)
            if (fams[i].ops && fams[i].ops->flush) fams[i].ops->flush();
        if (!lon) break;
    }
}

long sock_read(struct file *f, long va, long n)
{
    long r = sock_recv(f->sock, va, n, 0, 0, 0);
    flush_all();
    return r;
}

long sock_write(struct file *f, long va, long n)
{
    long r = sock_send(f->sock, va, n, 0, 0);
    flush_all();
    return r;
}

void sock_close_now(struct socket *s) { sock_finish_close(s); }

static void sock_finish_close(struct socket *s)
{
    /* a thread asleep in a call on it (another thread closed the
     * descriptor) holds no reference: woken, its call starts again and
     * finds the descriptor gone, instead of sleeping for ever */
    sock_wakeup(s);
    s->closing = 0;
    if (s->ops->close) s->ops->close(s);
    sock_free(s);
    flush_all();
}

void sock_close(struct file *f)
{
    struct socket *s = f->sock;
    f->sock = 0;
    if (!s) return;
    if (s->busy) { s->closing = 1; return; }      /* another thread copies: it closes when done */
    sock_finish_close(s);
}

long sock_poll(struct file *f, long events)
{
    struct socket *s = f->sock;
    long r = s->ops->poll ? s->ops->poll(s) : 0;
    if (s->rdshut && (events & POLLIN)) r = r | POLLIN;
    return r;
}

long sock_ioctl(struct file *f, long req, long va)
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
            if (devs[i] && !kstrcmp(devs[i]->name, ifr.name)) d = devs[i];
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

/* socketcall(n, args): the calls and their arguments as on Linux */
#define SO_SOCKET SOL_SOCKET_

static long socketcall(long call, long va)
{
    long a[6];
    char addr[SOCKADDR_MAX];
    int err;
    struct socket *s, *ns;
    if (copyin(cur, (char *)a, va, sizeof a) < 0) return -EFAULT;
    if (call == 1) {                                  /* socket(family, type, proto) */
        long type = a[1] % SOCK_NONBLOCK;
        if (type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW) return -EPROTOTYPE;
        if (!family_ops((int)a[0])) return -EAFNOSUPPORT;
        if (!(s = sock_new((int)a[0], (int)type, (int)a[2]))) return -ENFILE;
        s->nonblock = a[1] >= SOCK_NONBLOCK;
        if ((err = s->ops->create(s)) < 0) { sock_free(s); return err; }
        long fd = sock_fd(s);
        if (fd < 0) { s->ops->close(s); sock_free(s); }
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
    if (!(s = getsock(a[0], &err))) return err;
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
        long fd = sock_fd(ns);
        if (fd < 0) { ns->ops->close(ns); sock_free(ns); return fd; }
        long alen = 0;
        if (a[1] && ns->ops->getname(ns, addr, &alen, 1) == 0) putaddr(a[1], a[2], addr, alen);
        return fd;
    }
    case 6: case 7: {                                 /* getsockname, getpeername */
        long alen = 0;
        if ((err = s->ops->getname(s, addr, &alen, call == 7)) < 0) return err;
        return putaddr(a[1], a[2], addr, alen);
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

/* ---- bytes on the wire ---- */

long get16(const u8 *p) { return p[0] * 256 + p[1]; }
long get32(u8 *p)
{
    return (((long)p[0] * 256 + p[1]) * 256 + p[2]) * 256 + p[3];
}
void put16(u8 *p, long v) { p[0] = (u8)(v / 256 % 256); p[1] = (u8)(v % 256); }
void put32(u8 *p, long v)
{
    p[0] = (u8)(v / 16777216 % 256);
    p[1] = (u8)(v / 65536 % 256);
    p[2] = (u8)(v / 256 % 256);
    p[3] = (u8)(v % 256);
}

long net_csum(u8 *p, long n, long sum)
{
    long i = 0;
#if defined(__riscv) || defined(__x86_64__)
    /* a byte machine (little endian): the middle of an even-aligned
     * buffer is summed eight bytes a load. The one's complement sum of
     * the little-endian 16-bit words is the byte swap of the sum of the
     * big-endian ones (RFC 1071, "byte order independence"), so it is
     * folded to 16 bits and swapped before it joins the rest. Before,
     * a byte at a time, the sum of a full segment took 20 us on the
     * VisionFive 2: a third of its receive path. */
    if ((long)p % 2 == 0) {
        for (; i + 1 < n && (long)(p + i) % 8; i += 2) sum += p[i] * 256 + p[i + 1];
        unsigned long le = 0;
        const unsigned long *w = (const unsigned long *)(p + i);
        long words = (n - i) / 8;
#if defined(__riscv) && !defined(__trinix_archcheck__)
        le = rv_csum64(w, words);             /* entry.tas: 3 instructions a word */
        le = (le & 0xffffffffUL) + (le >> 32);
#else
        for (long k = 0; k < words; k++) le += (w[k] & 0xffffffffUL) + (w[k] >> 32);
#endif
        i += words * 8;
        while (le > 65535) le = (le & 65535) + (le >> 16);
        sum += (long)(((le & 255) << 8) | (le >> 8));
    }
#endif
    for (; i + 1 < n; i += 2) sum += p[i] * 256 + p[i + 1];
    if (i < n) sum += p[i] * 256;
    while (sum > 65535) sum = sum % 65536 + sum / 65536;
    return sum;
}

long net_csum_fold(long sum)
{
    while (sum > 65535) sum = sum % 65536 + sum / 65536;
    return 65535 - sum;
}

long sys_socketcall(long call, long va)
{
    long r = socketcall(call, va);
    flush_all();
    return r;
}
