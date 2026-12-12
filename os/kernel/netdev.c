/* Ethernet dispatch, device queues and loopback. */
#include "kernel.h"
#include "net.h"

static struct netdev *devs[NNETDEV + 1];             /* by ifindex, 1.. */
static void (*dev_poll[NNETDEV + 1])(void);
static void (*dev_links[NNETDEV + 1])(void);
static struct proto { long type; void (*rx)(int, u8 *, long); } protos[NPROTO];
static u8 *ether[NCPU];
#define ebuf ether[arch_hartid()]

/* ---- lo, the loopback device ----
 * A frame sent on lo waits in a queue and comes back in through net_rx
 * at the end of the socket call that sent it (or on the timer), never
 * inside the protocol code that sent it. */
#define NLOOP 64                                     /* room for a burst from a scaled TCP window (1 MiB / 32 KiB, the ACKs) */
#define NLOOP_MIN 16                                 /* if those 2 MiB are not there */
static struct netdev lo;
static struct loframe { long len; u8 data[NET_MAXFRAME]; } lo_min[NLOOP_MIN];
static struct loframe *loq;
static int loh, lot, locap;
static long lon;
static int draining;

#define lo_resv reservations[arch_hartid()]
static u8 *reservations[NCPU];                                   /* the slot lo_txbuf gave out, 0 none */

/* Where the next frame on lo will wait, for a sender that builds its
 * frame there (TCP's segments): net_xmit of that very pointer queues it
 * without a copy. 0 when the queue is full. Until lo_txdone, any other
 * sender waits on the transmit lock. */
u8 *lo_txbuf(void)
{
    NET_TX(&lo);
    if (arch_cas(&lon, 0, 0) == locap) { net_drop(&lo.tx_lock); return 0; }
    lo_resv = loq[lot].data;
    return lo_resv;
}

void lo_txdone(void) { lo_resv = 0; net_drop(&lo.tx_lock); }

static long lo_xmit(struct netdev *d, u8 *frame, long len)
{
    if (arch_cas(&lon, 0, 0) == locap) return -ENOBUFS;
    struct loframe *f = &loq[lot];
    if (frame != f->data) {
        if (lo_resv) return -ENOBUFS;
        kmemcpy(f->data, frame, len);
    }
    f->len = len;
    lot = (lot + 1) % locap;
    return len;
}

/* Each frame is read where it waits: its slot stays taken (lon counts
 * it) until net_rx is done with it, so what net_rx sends on lo meanwhile
 * goes to other slots. A copy to a buffer of its own cost a pass over
 * every byte that crossed lo. */
void lo_drain(void)
{
    NET_RX(&lo);
    if (draining) { net_drop(&lo.rx_lock); return; }
    draining = 1;
    while (arch_cas(&lon, 0, 0)) {
        struct loframe *f = &loq[loh];
        net_drop(&lo.rx_lock);
        net_rx(&lo, f->data, f->len);
        NET_RX(&lo);
        loh = (loh + 1) % locap;
        net_add(&lon, -1);
    }
    draining = 0;
    net_drop(&lo.rx_lock);
}

void net_init(void)
{
    net_config();
    for (int i = 0; i < ncpu; i++) {
        ether[i] = (u8 *)frames_alloc((NET_MAXFRAME + PAGE - 1) / PAGE);
        if (!ether[i]) panic("network scratch");
    }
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
    net_leave();
}

/* ---- devices ---- */

int netdev_register(struct netdev *d)
{
    NET_HELD("netdev_register");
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

int netdev_register_polled(struct netdev *d, void (*poll)(void), void (*links)(void))
{
    int i = netdev_register(d);
    if (i > 0) { dev_poll[i] = poll; dev_links[i] = links; }
    return i;
}

void netdev_unregister(struct netdev *d)
{
    NET_HELD("netdev_unregister");
    bpf_unregister_netdev(d);
    int i = d->index;
    if (i > 0 && i <= NNETDEV && devs[i] == d) {
        dev_poll[i] = 0;
        dev_links[i] = 0;
        devs[i] = 0;
    }
    d->index = 0;
}

struct netdev *netdev_get(int ifindex)
{
    return ifindex > 0 && ifindex <= NNETDEV ? devs[ifindex] : 0;
}

int rx_checks[NCPU], rx_changes[NCPU];

void net_rx(struct netdev *d, u8 *frame, long len)
{
    NET_HELD("net_rx");
    if (!d->up) return;
    bpf_tap(d, frame, len, 0);
    NET_RX(d);
    if (len < ETH_HLEN) { d->rx_dropped++; net_drop(&d->rx_lock); return; }
    d->rx_packets++;
    d->rx_bytes += len;
    net_drop(&d->rx_lock);
    long type = get16(frame + 12);
    for (int i = 0; i < NPROTO; i++)
        if (protos[i].rx && protos[i].type == type) { protos[i].rx(d->index, frame, len); return; }
    /* Ordinary LAN traffic can use ethertypes we do not implement. */
}

static long transmit(struct netdev *d, u8 *frame, long len)
{
    net_assert(&d->tx_lock);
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
    if (d == &lo) net_add(&lon, 1);   /* publish after the tap */
    return r;
}

long net_xmit(int ifindex, u8 *frame, long len)
{
    NET_HELD("net_xmit");
    struct netdev *d = netdev_get(ifindex);
    if (!d) return -ENODEV;
    int reserved = d == &lo && lo_resv == frame;
    if (!reserved) NET_TX(d);
    long r = transmit(d, frame, len);
    if (!reserved) net_drop(&d->tx_lock);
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

int lo_pending(void) { return arch_cas(&lon, 0, 0) != 0; }

void netdev_links(void)
{
    for (int i = 1; i <= NNETDEV; i++)
        if (dev_links[i]) dev_links[i]();
}

void netdev_poll(void)
{
    for (int i = 1; i <= NNETDEV; i++)
        if (dev_poll[i]) dev_poll[i]();
}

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
