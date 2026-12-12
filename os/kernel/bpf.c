/* bpf.c - /dev/bpf: BPF descriptors, filters, buffering and ioctls.
 * The interface follows FreeBSD bpf(4) closely enough for libpcap's
 * pcap-bpf.c: cloning opens, one store and one hold/free buffer,
 * microsecond realtime timestamps, and native-endian control structs. */
#include "kernel.h"
#include "net.h"
#include <stddef.h>
#include <limits.h>
#include <net/bpf.h>

struct bpf_d {
    struct netwait wait;              /* first: the sleep channel */
    int used;
    int ifindex, promisc, immediate, hdrcmplt, direction;
    u_int bufsize;
    long rto_ms, rto_sec, rto_usec;
    u8 *buf[2], *sbuf, *hbuf, *fbuf;
    long slen, hlen;
    int bufpages;
    struct bpf_insn *filter;
    u_int flen;
    int filtframes;
    u_int recv, drop;
};

static struct ktab bpftab = { sizeof(struct bpf_d), 1 };
static u8 wbuf[NET_MAXFRAME];

static struct bpf_d *bpf_lookup(struct file *f)
{
    return f->bpf;
}

static void bpf_reset(struct bpf_d *d)
{
    if (d->buf[0]) {
        d->sbuf = d->buf[0];
        d->fbuf = d->buf[1];
    } else d->sbuf = d->fbuf = 0;
    d->hbuf = 0;
    d->slen = d->hlen = 0;
    d->recv = d->drop = 0;
}

static void bpf_release_buffers(struct bpf_d *d)
{
    if (d->buf[0]) frames_release(d->buf[0], d->bufpages);
    if (d->buf[1]) frames_release(d->buf[1], d->bufpages);
    d->buf[0] = d->buf[1] = d->sbuf = d->hbuf = d->fbuf = 0;
}

static void bpf_release_filter(struct bpf_d *d)
{
    if (d->filter) frames_release(d->filter, d->filtframes);
    d->filter = 0;
    d->flen = 0;
    d->filtframes = 0;
}

static int bpf_buffers(struct bpf_d *d)
{
    if (d->buf[0]) return 0;
    int pages = (int)((d->bufsize + PAGE - 1) / PAGE);
    d->buf[0] = (u8 *)frames_alloc(pages);
    if (!d->buf[0]) return -ENOBUFS;
    d->buf[1] = (u8 *)frames_alloc(pages);
    if (!d->buf[1]) {
        frames_release(d->buf[0], pages);
        d->buf[0] = 0;
        return -ENOBUFS;
    }
    d->bufpages = pages;
    bpf_reset(d);
    return 0;
}

static void bpf_promisc(struct bpf_d *d, int on)
{
    struct netdev *nd = netdev_get(d->ifindex);
    if (!nd || d->promisc == on) return;
    d->promisc = on;
    nd->promisc += on ? 1 : -1;
    if (nd->promisc < 0) nd->promisc = 0;
    if (nd->setpromisc) nd->setpromisc(nd, nd->promisc > 0);
}

int bpf_open(struct file *f)
{
    if (cur->uid != 0 || jailed()) return -EACCES;
    for (long i = 0;; i++) {
        if (i >= ktab_len(&bpftab) && ktab_grow(&bpftab) < 0) return -ENFILE;
        struct bpf_d *d = (struct bpf_d *)ktab_at(&bpftab, i);
        if (d->used) continue;
        kmemset((char *)d + sizeof d->wait, 0, sizeof *d - sizeof d->wait);
        d->used = 1;
        d->bufsize = 4096;
        d->direction = BPF_D_INOUT;
        f->bpf = d;
        return 0;
    }
}

void bpf_close(struct file *f)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d) return;
    net_take(&d->wait.lock, NET_CAPTURE);
    net_wake(&d->wait);
    net_drop(&d->wait.lock);
    bpf_promisc(d, 0);
    bpf_release_filter(d);
    bpf_release_buffers(d);
    d->used = 0;
    d->ifindex = 0;
    f->bpf = 0;
}

/* an interface went away: bound descriptors become detached and wake */
void bpf_unregister_netdev(struct netdev *nd)
{
    for (int i = 0; i < ktab_len(&bpftab); i++) {
        struct bpf_d *d = (struct bpf_d *)ktab_at(&bpftab, i);
        if (d && d->used && d->ifindex == nd->index) {
            d->ifindex = 0;
            d->promisc = 0;
            net_take(&d->wait.lock, NET_CAPTURE);
            net_wake(&d->wait);
            net_drop(&d->wait.lock);
        }
    }
}

/* The record header is padded so that the network-layer header lands
 * aligned, as BSD does: header + Ethernet header is BPF_WORDALIGNed. */
static int bpf_hdrlen(void)
{
    int raw = (int)offsetof(struct bpf_hdr, bh_hdrlen) + (int)sizeof(((struct bpf_hdr *)0)->bh_hdrlen);
    return (int)BPF_WORDALIGN(raw + ETH_HLEN) - ETH_HLEN;
}

static int bpf_valid(struct bpf_insn *p, u_int len)
{
    if (len > BPF_MAXINSNS) return 0;
    if (!len) return 1;
    for (u_int i = 0; i < len; i++) {
        u_short code = p[i].code;
        switch (BPF_CLASS(code)) {
        case BPF_LD:
            if (BPF_SIZE(code) != BPF_W && BPF_SIZE(code) != BPF_H && BPF_SIZE(code) != BPF_B) return 0;
            switch (BPF_MODE(code)) {
            case BPF_ABS: case BPF_IND:
                if (BPF_SIZE(code) != BPF_W && BPF_SIZE(code) != BPF_H && BPF_SIZE(code) != BPF_B) return 0;
                break;
            case BPF_LEN:
                if (BPF_SIZE(code) != BPF_W) return 0;
                break;
            case BPF_IMM:
                if (BPF_SIZE(code) != BPF_W) return 0;
                break;
            case BPF_MEM:
                if (BPF_SIZE(code) != BPF_W || p[i].k >= BPF_MEMWORDS) return 0;
                break;
            default: return 0;
            }
            if (BPF_MODE(code) == BPF_ABS || BPF_MODE(code) == BPF_IND) break;
            if (BPF_SIZE(code) != BPF_W) return 0;
            break;
        case BPF_LDX:
            if (code == (u_short)(BPF_LDX|BPF_W|BPF_IMM) || code == (u_short)(BPF_LDX|BPF_W|BPF_LEN) ||
                code == (u_short)(BPF_LDX|BPF_B|BPF_MSH)) break;
            if (code != (u_short)(BPF_LDX|BPF_W|BPF_MEM) || p[i].k >= BPF_MEMWORDS) return 0;
            break;
        case BPF_ST:
            if (code != BPF_ST || p[i].k >= BPF_MEMWORDS) return 0;
            break;
        case BPF_STX:
            if (code != BPF_STX || p[i].k >= BPF_MEMWORDS) return 0;
            break;
        case BPF_ALU:
            if (code == (u_short)(BPF_ALU|BPF_NEG)) break;
            if (BPF_SRC(code) != BPF_K && BPF_SRC(code) != BPF_X) return 0;
            switch (BPF_OP(code)) {
            case BPF_ADD: case BPF_SUB: case BPF_MUL: case BPF_DIV:
            case BPF_OR: case BPF_AND: case BPF_LSH: case BPF_RSH:
            case BPF_MOD: case BPF_XOR:
                if ((BPF_OP(code) == BPF_DIV || BPF_OP(code) == BPF_MOD) &&
                    BPF_SRC(code) == BPF_K && p[i].k == 0) return 0;
                break;
            default: return 0;
            }
            break;
        case BPF_JMP:
            if (code == (u_short)(BPF_JMP|BPF_JA)) {
                if (p[i].jt || p[i].jf || p[i].k >= len - i - 1) return 0;
                break;
            }
            if (BPF_SRC(code) != BPF_K && BPF_SRC(code) != BPF_X) return 0;
            switch (BPF_OP(code)) {
            case BPF_JEQ: case BPF_JGT: case BPF_JGE: case BPF_JSET:
                if (i + p[i].jt + 1 >= len || i + p[i].jf + 1 >= len) return 0;
                break;
            default: return 0;
            }
            break;
        case BPF_RET:
            if (code != (u_short)(BPF_RET|BPF_K) && code != (u_short)(BPF_RET|BPF_A)) return 0;
            break;
        case BPF_MISC:
            if (code != (u_short)(BPF_MISC|BPF_TAX) && code != (u_short)(BPF_MISC|BPF_TXA)) return 0;
            break;
        default: return 0;
        }
    }
    return BPF_CLASS(p[len - 1].code) == BPF_RET;
}

/* classic BPF, with big-endian packet loads; out of range rejects */
static u_int bpf_filter(struct bpf_insn *pc, u8 *p, u_int wirelen, u_int caplen)
{
    uint32_t a = 0, x = 0, mem[BPF_MEMWORDS];
    kmemset((char *)mem, 0, sizeof mem);
    for (;;) {
        uint32_t k = pc->k;
        switch (pc->code) {
        case BPF_RET|BPF_K: return k;
        case BPF_RET|BPF_A: return a;
        case BPF_LD|BPF_W|BPF_LEN: a = wirelen; break;
        case BPF_LDX|BPF_W|BPF_LEN: x = wirelen; break;
        case BPF_LD|BPF_W|BPF_IMM: a = k; break;
        case BPF_LDX|BPF_W|BPF_IMM: x = k; break;
        case BPF_LD|BPF_W|BPF_MEM: a = mem[k]; break;
        case BPF_LDX|BPF_W|BPF_MEM: x = mem[k]; break;
        case BPF_ST: mem[k] = a; break;
        case BPF_STX: mem[k] = x; break;
        case BPF_ALU|BPF_ADD|BPF_K: a += k; break;
        case BPF_ALU|BPF_ADD|BPF_X: a += x; break;
        case BPF_ALU|BPF_SUB|BPF_K: a -= k; break;
        case BPF_ALU|BPF_SUB|BPF_X: a -= x; break;
        case BPF_ALU|BPF_MUL|BPF_K: a *= k; break;
        case BPF_ALU|BPF_MUL|BPF_X: a *= x; break;
        case BPF_ALU|BPF_DIV|BPF_K: a /= k; break;
        case BPF_ALU|BPF_DIV|BPF_X: if (!x) return 0; a /= x; break;
        case BPF_ALU|BPF_OR|BPF_K: a |= k; break;
        case BPF_ALU|BPF_OR|BPF_X: a |= x; break;
        case BPF_ALU|BPF_AND|BPF_K: a &= k; break;
        case BPF_ALU|BPF_AND|BPF_X: a &= x; break;
        case BPF_ALU|BPF_LSH|BPF_K: a <<= k; break;
        case BPF_ALU|BPF_LSH|BPF_X: a <<= x; break;
        case BPF_ALU|BPF_RSH|BPF_K: a >>= k; break;
        case BPF_ALU|BPF_RSH|BPF_X: a >>= x; break;
        case BPF_ALU|BPF_NEG: a = (uint32_t)-a; break;
        case BPF_ALU|BPF_MOD|BPF_K: a %= k; break;
        case BPF_ALU|BPF_MOD|BPF_X: if (!x) return 0; a %= x; break;
        case BPF_ALU|BPF_XOR|BPF_K: a ^= k; break;
        case BPF_ALU|BPF_XOR|BPF_X: a ^= x; break;
        case BPF_MISC|BPF_TAX: x = a; break;
        case BPF_MISC|BPF_TXA: a = x; break;
        case BPF_LDX|BPF_B|BPF_MSH:
            if (k >= caplen) return 0;
            x = (p[k] & 0xf) << 2;
            break;
        default:
            if (BPF_CLASS(pc->code) == BPF_LD) {
                uint32_t off = k;
                if (BPF_MODE(pc->code) == BPF_IND) {
                    if (k > caplen || x > caplen - k) return 0;
                    off += x;
                }
                if (BPF_SIZE(pc->code) == BPF_W) {
                    if (off > caplen || caplen - off < 4) return 0;
                    a = ((uint32_t)p[off] << 24) | ((uint32_t)p[off+1] << 16) |
                        ((uint32_t)p[off+2] << 8) | p[off+3];
                } else if (BPF_SIZE(pc->code) == BPF_H) {
                    if (off > caplen || caplen - off < 2) return 0;
                    a = ((uint32_t)p[off] << 8) | p[off+1];
                } else {
                    if (off >= caplen) return 0;
                    a = p[off];
                }
                break;
            }
            if (BPF_CLASS(pc->code) != BPF_JMP) return 0;
            if (BPF_OP(pc->code) == BPF_JA) pc += k;
            else {
                uint32_t v = BPF_SRC(pc->code) == BPF_X ? x : k;
                int yes = 0;
                switch (BPF_OP(pc->code)) {
                case BPF_JEQ: yes = a == v; break;
                case BPF_JGT: yes = a > v; break;
                case BPF_JGE: yes = a >= v; break;
                case BPF_JSET: yes = (a & v) != 0; break;
                }
                int step = yes ? pc->jt : pc->jf;
                pc += step;
            }
        }
        pc++;
    }
}

static void rotate_in(struct bpf_d *d)
{
    u8 *h = d->sbuf;
    d->sbuf = d->fbuf;
    d->fbuf = 0;
    d->hbuf = h;
    d->hlen = d->slen;
    d->slen = 0;
}

static void catch_packet(struct bpf_d *d, u8 *frame, long len, u_int snaplen)
{
    int hdrlen = bpf_hdrlen();
    u_int caplen = snaplen < (u_int)len ? snaplen : (u_int)len;
    if ((long)caplen > d->bufsize - hdrlen) caplen = d->bufsize > hdrlen ? (u_int)(d->bufsize - hdrlen) : 0;
    long totlen = hdrlen + caplen;
    long curlen = BPF_WORDALIGN(d->slen);
    if (curlen + totlen > d->bufsize) {
        if (!d->fbuf) {
            d->drop++;
            return;
        }
        rotate_in(d);
        net_wake(&d->wait);
        curlen = 0;
    }
    long pad = curlen - d->slen;
    while (pad-- > 0) d->sbuf[d->slen + pad] = 0;
    struct bpf_hdr h;
    realtime_usec(&h.bh_tstamp.tv_sec, &h.bh_tstamp.tv_usec);
    h.bh_caplen = caplen;
    h.bh_datalen = (u_int)len;
    h.bh_hdrlen = (u_short)hdrlen;
    kmemset((char *)(d->sbuf + curlen), 0, hdrlen);
    kmemcpy((char *)(d->sbuf + curlen), (char *)&h, offsetof(struct bpf_hdr, bh_hdrlen) + sizeof h.bh_hdrlen);
    kmemcpy((char *)(d->sbuf + curlen + hdrlen), (char *)frame, caplen);
    d->slen = curlen + totlen;
    if (d->immediate || curlen + totlen == d->bufsize) net_wake(&d->wait);
}

/* direction: 0 receive, 1 transmit. Configuration pins the descriptor and filter. */
void bpf_tap(struct netdev *nd, u8 *frame, long len, int outgoing)
{
    for (int i = 0; i < ktab_len(&bpftab); i++) {
        struct bpf_d *d = (struct bpf_d *)ktab_at(&bpftab, i);
        if (!d || !d->used || d->ifindex != nd->index || !d->sbuf) continue;
        if (d->direction == BPF_D_IN && outgoing) continue;
        if (d->direction == BPF_D_OUT && !outgoing) continue;
        net_take(&d->wait.lock, NET_CAPTURE);
        d->recv++;
        u_int snaplen = 0xffffffffU;
        if (!d->filter || (snaplen = bpf_filter(d->filter, frame, (u_int)len, (u_int)len)))
            catch_packet(d, frame, len, snaplen);
        net_drop(&d->wait.lock);
    }
}

static long read_hold(struct bpf_d *d, long va, long n)
{
    long k = d->hlen;
    if (copyout(cur, va, (char *)d->hbuf, k) < 0) return -EFAULT;
    d->fbuf = d->hbuf;
    d->hbuf = 0;
    d->hlen = 0;
    if (cur->timedout) { cur->timedout = 0; cur->wake = 0; }
    return k;
}

static long try_read(struct file *f, long va, long n)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d) return -EINVAL;
    if (!d->ifindex) return -ENXIO;
    if (n != (long)d->bufsize) return -EINVAL;
    if (d->hbuf) return read_hold(d, va, n);
    if (d->slen && (d->immediate || f->nonblock || cur->timedout)) {
        rotate_in(d);
        return read_hold(d, va, n);
    }
    if (cur->timedout) {
        cur->timedout = 0;
        cur->wake = 0;
        return 0;
    }
    if (f->nonblock) return -EAGAIN;
    if (d->rto_ms && !cur->wake) {
        long w = clock_ms() + d->rto_ms;
        cur->wake = w > 0 ? w : LONG_MAX;
    }
    return -EAGAIN;
}

long bpf_read(struct file *f, long va, long n)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d) return -EINVAL;
    net_take(&d->wait.lock, NET_CAPTURE);
    long result = try_read(f, va, n);
    net_drop(&d->wait.lock);
    if (result != -EAGAIN || f->nonblock) return result;
    net_unlock();
    sleep_on((long)d);
    net_read();
    return 0;
}

long bpf_write(struct file *f, long va, long n)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d || !d->ifindex) return -ENXIO;
    struct netdev *nd = netdev_get(d->ifindex);
    if (!nd) return -ENXIO;
    if (n <= 0 || n > NET_MAXFRAME) return -EMSGSIZE;          /* net_xmit checks the device's MTU */
    if (copyin(cur, (char *)wbuf, va, n) < 0) return -EFAULT;
    if (!d->hdrcmplt && n >= 12) {
        for (int i = 0; i < 6; i++) wbuf[6 + i] = nd->mac[i];
    }
    return net_xmit(d->ifindex, wbuf, n);
}

static int copy_u32(long va, u_int *v, int out)
{
    return out ? copyout(cur, va, (char *)v, sizeof(u_int)) : copyin(cur, (char *)v, va, sizeof(u_int));
}

static int set_filter(struct bpf_d *d, long va, int reset)
{
    struct bpf_program fp;
    if (copyin(cur, (char *)&fp, va, sizeof fp) < 0) return -EFAULT;
    if (fp.bf_len > BPF_MAXINSNS || (fp.bf_len && !fp.bf_insns)) return -EINVAL;
    struct bpf_insn *ni = 0;
    int frames = 0;
    if (fp.bf_len) {
        long bytes = fp.bf_len * (long)sizeof(struct bpf_insn);
        frames = (int)((bytes + PAGE - 1) / PAGE);
        ni = (struct bpf_insn *)frames_alloc(frames);
        if (!ni) return -ENOMEM;
        if (copyin(cur, (char *)ni, (long)fp.bf_insns, bytes) < 0) {
            frames_release(ni, frames);
            return -EFAULT;
        }
        if (!bpf_valid(ni, fp.bf_len)) {
            frames_release(ni, frames);
            return -EINVAL;
        }
    }
    bpf_release_filter(d);
    d->filter = ni;
    d->flen = fp.bf_len;
    d->filtframes = frames;
    if (reset) bpf_reset(d);
    return 0;
}

int bpf_chans(struct file *f, long *c)
{
    struct bpf_d *d = bpf_lookup(f);
    c[0] = (long)d;
    return d ? 1 : -1;
}

long bpf_poll(struct file *f)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d || !d->ifindex) return POLLERR;
    net_take(&d->wait.lock, NET_CAPTURE);
    long r = POLLOUT;
    if (d->hbuf || (d->immediate && d->slen)) r += POLLIN;
    net_drop(&d->wait.lock);
    return r;
}

long bpf_ioctl(struct file *f, long req, long va)
{
    struct bpf_d *d = bpf_lookup(f);
    if (!d) return -EINVAL;
    if (req == FIONREAD) {
        int n = (int)(d->hlen + d->slen);
        return copyout(cur, va, (char *)&n, sizeof n) < 0 ? -EFAULT : 0;
    }
    if (req == FIONBIO) {
        int v;
        if (copyin(cur, (char *)&v, va, sizeof v) < 0) return -EFAULT;
        f->nonblock = v != 0;
        return 0;
    }
    switch ((unsigned long)req) {
    case BIOCVERSION: {
        struct bpf_version v = { BPF_MAJOR_VERSION, BPF_MINOR_VERSION };
        return copyout(cur, va, (char *)&v, sizeof v) < 0 ? -EFAULT : 0;
    }
    case BIOCGBLEN:
    case BIOCSBLEN: {
        u_int v;
        if (req == BIOCSBLEN) {
            if (copyin(cur, (char *)&v, va, sizeof v) < 0) return -EFAULT;
            if (d->ifindex) return -EINVAL;
            if (v < BPF_MINBUFSIZE) v = BPF_MINBUFSIZE;
            if (v > BPF_MAXBUFSIZE) v = BPF_MAXBUFSIZE;
            d->bufsize = v;
        } else v = d->bufsize;
        return copyout(cur, va, (char *)&v, sizeof v) < 0 ? -EFAULT : 0;
    }
    case BIOCSETIF: {
        struct ifreq ifr;
        if (copyin(cur, (char *)&ifr, va, sizeof ifr) < 0) return -EFAULT;
        ifr.name[sizeof ifr.name - 1] = 0;
        struct netdev *nd = 0;
        for (int i = 1; i <= NNETDEV; i++) {
            nd = netdev_get(i);
            if (nd && !kstrcmp(nd->name, ifr.name)) break;
            nd = 0;
        }
        if (!nd) return -ENXIO;
        if (!nd->up) return -ENETDOWN;
        if (bpf_buffers(d) < 0) return -ENOBUFS;
        if (d->ifindex != nd->index) {
            bpf_promisc(d, 0);
            d->ifindex = nd->index;
        }
        bpf_reset(d);
        return 0;
    }
    case BIOCGETIF: {
        if (!d->ifindex) return -ENXIO;
        struct netdev *nd = netdev_get(d->ifindex);
        if (!nd) return -ENXIO;
        struct ifreq ifr;
        kmemset((char *)&ifr, 0, sizeof ifr);
        safestrcpy(ifr.name, nd->name, sizeof ifr.name);
        return copyout(cur, va, (char *)&ifr, sizeof ifr) < 0 ? -EFAULT : 0;
    }
    case BIOCGDLT: {
        if (!d->ifindex) return -EINVAL;
        u_int v = DLT_EN10MB;
        return copyout(cur, va, (char *)&v, sizeof v) < 0 ? -EFAULT : 0;
    }
    case BIOCGDLTLIST: {
        if (!d->ifindex) return -EINVAL;
        struct bpf_dltlist bl;
        u_int one = DLT_EN10MB;
        if (copyin(cur, (char *)&bl, va, sizeof bl) < 0) return -EFAULT;
        if (!bl.bfl_list) {
            bl.bfl_len = 1;
        } else {
            if (bl.bfl_len < 1) return -ENOMEM;
            if (copyout(cur, (long)bl.bfl_list, (char *)&one, sizeof one) < 0) return -EFAULT;
            bl.bfl_len = 1;
        }
        return copyout(cur, va, (char *)&bl, sizeof bl) < 0 ? -EFAULT : 0;
    }
    case BIOCSETF: return set_filter(d, va, 1);
    case BIOCSETFNR: return set_filter(d, va, 0);
    case BIOCIMMEDIATE: {
        u_int v;
        if (copy_u32(va, &v, 0) < 0) return -EFAULT;
        d->immediate = v != 0;
        return 0;
    }
    case BIOCPROMISC:
        if (!d->ifindex) return -EINVAL;
        bpf_promisc(d, 1);
        return 0;
    case BIOCFLUSH:
        bpf_reset(d);
        return 0;
    case BIOCGSTATS: {
        struct bpf_stat s = { d->recv, d->drop };
        return copyout(cur, va, (char *)&s, sizeof s) < 0 ? -EFAULT : 0;
    }
    case BIOCSRTIMEOUT: {
        struct timeval tv;
        if (copyin(cur, (char *)&tv, va, sizeof tv) < 0) return -EFAULT;
        if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= 1000000) return -EINVAL;
        d->rto_sec = tv.tv_sec;
        d->rto_usec = tv.tv_usec;
        if (!tv.tv_sec && !tv.tv_usec) d->rto_ms = 0;
        else {
            long ms = tv.tv_sec * 1000 + (tv.tv_usec + 999) / 1000;
            d->rto_ms = ms < 0 ? LONG_MAX / 2 : ms;
        }
        return 0;
    }
    case BIOCGRTIMEOUT: {
        struct timeval tv = { d->rto_sec, d->rto_usec };
        return copyout(cur, va, (char *)&tv, sizeof tv) < 0 ? -EFAULT : 0;
    }
    case BIOCSHDRCMPLT: case BIOCGHDRCMPLT: {
        u_int v;
        if (req == BIOCSHDRCMPLT) {
            if (copy_u32(va, &v, 0) < 0) return -EFAULT;
            d->hdrcmplt = v != 0;
        } else v = d->hdrcmplt;
        return copy_u32(va, &v, 1) < 0 ? -EFAULT : 0;
    }
    case BIOCSDIRECTION: case BIOCGDIRECTION: {
        u_int v;
        if (req == BIOCSDIRECTION) {
            if (copy_u32(va, &v, 0) < 0) return -EFAULT;
            if (v > BPF_D_OUT) return -EINVAL;
            d->direction = (int)v;
        } else v = (u_int)d->direction;
        return copy_u32(va, &v, 1) < 0 ? -EFAULT : 0;
    }
    case BIOCSDLT: {
        u_int v;
        if (copy_u32(va, &v, 0) < 0) return -EFAULT;
        return v == DLT_EN10MB ? 0 : -EINVAL;
    }
    default: return -ENOTTY;
    }
}
