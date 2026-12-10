/* Shared IPv4 reassembly for inet4 and the emulator gateway. The caller
 * validates each IP header and serializes access to the table. */
#ifndef IP4_FRAG_H
#define IP4_FRAG_H

#define IP4_MAX 32768                   /* bytes including the IP header */
#define IP4_REASS 4
#define IP4_REASS_MS 30000
#define IP4_HMAX 60

struct ip4_frag {
    ip4_time until;
    int iface, id, proto, hl, end, more_end, covered, rejected;
    unsigned char addrs[8];
    unsigned char seen[IP4_MAX / 8];   /* one entry per aligned payload block */
    unsigned char packet[IP4_HMAX + IP4_MAX - 20];
};

/* Fragment ip (len bytes, header included) to mtu, calling emit with
 * each fragment. out is scratch space of mtu bytes. A datagram already
 * fragmented is fragmented further under its own offset; the caller has
 * already refused the DF case. */
typedef long (*ip4_frag_emit)(void *ctx, const unsigned char *p, long n);

static long ip4_hcsum(const unsigned char *h, long hl)
{
    long sum = 0, i = 0;
    for (; i + 1 < hl; i += 2) sum += h[i] * 256 + h[i + 1];
    if (i < hl) sum += h[i] * 256;
    while (sum > 65535) sum = sum % 65536 + sum / 65536;
    return 65535 - sum;
}

static long ip4_fragment(const unsigned char *ip, long len, long mtu, unsigned char *out,
                         ip4_frag_emit emit, void *ctx)
{
    long hl = ip[0] % 16 * 4, payload = len - hl;
    long bits = get16(ip + 6), base = bits % 8192 * 8, more = bits / 8192 % 2;
    if (hl < 20 || payload < 0 || len > IP4_MAX || mtu < hl + 8) return -1;
    long step = (mtu - hl) / 8 * 8;
    for (long off = 0; off < payload; off += step) {
        long n = payload - off;
        if (n > step) n = step;
        FRAG_COPY(out, ip, hl);
        put16(out + 2, hl + n);
        put16(out + 6, (base + off) / 8 + (more || off + n < payload ? 8192 : 0));
        put16(out + 10, 0);
        put16(out + 10, ip4_hcsum(out, hl));
        FRAG_COPY(out + hl, ip + hl + off, n);
        long r = emit(ctx, out, hl + n);
        if (r < 0) return r;
    }
    return len;
}

static void ip4_expire(struct ip4_frag *table, ip4_time now)
{
    for (int i = 0; i < IP4_REASS; i++)
        if (table[i].until <= now) table[i].until = 0;
}

/* Returns a complete packet, valid until the next call on this table.
 * FRAG_COPY and FRAG_ZERO are provided by the caller. */
static unsigned char *ip4_reass(struct ip4_frag *table, ip4_time now,
                               int iface, const unsigned char *p, int hl, int n)
{
    int bits = get16(p + 6), off = bits % 8192 * 8;
    int more = bits / 8192 % 2, end = off + n;
    if (bits >= 16384 || n <= 0 || (more && n % 8) || end > IP4_MAX - 20) return 0;

    int id = get16(p + 4);
    struct ip4_frag *f = 0, *free_slot = 0;
    ip4_expire(table, now);
    for (int i = 0; i < IP4_REASS; i++) {
        struct ip4_frag *e = &table[i];
        if (!e->until) { if (!free_slot) free_slot = e; continue; }
        if (e->iface != iface || e->id != id || e->proto != p[9]) continue;
        int k;
        for (k = 0; k < 8 && e->addrs[k] == p[12 + k]; k++) {}
        if (k == 8) { f = e; break; }
    }
    if (!f) {
        if (!free_slot) return 0;
        f = free_slot;
        f->until = now + IP4_REASS_MS;
        f->iface = iface;
        f->id = id;
        f->proto = p[9];
        f->hl = f->end = f->more_end = f->covered = f->rejected = 0;
        FRAG_COPY(f->addrs, p + 12, 8);
        FRAG_ZERO(f->seen, sizeof f->seen);
    }
    if (f->rejected) return 0;
    if (!off && !f->hl) {
        f->hl = hl;
        FRAG_COPY(f->packet + IP4_HMAX - hl, p, hl);
    }
    if ((f->end && (end > f->end || (more ? end == f->end : end != f->end))) ||
        (!more && end <= f->more_end)) {
        f->rejected = 1;
        return 0;
    }
    if (more) {
        if (end > f->more_end) f->more_end = end;
    } else f->end = end;
    int h = f->hl ? f->hl : 20;
    if (f->end + h > IP4_MAX || f->more_end + h >= IP4_MAX) {
        f->rejected = 1;
        return 0;
    }
    unsigned char *data = f->packet + IP4_HMAX;
    for (int pos = off; pos < end; pos += 8) {
        int last = pos + 8 < end ? pos + 8 : end;
        if (f->seen[pos / 8]) {
            for (int i = pos; i < last; i++)
                if (data[i] != p[hl + i - off]) {
                    f->rejected = 1;       /* quarantine the key until its deadline */
                    return 0;
                }
        } else {
            f->seen[pos / 8] = 1;
            f->covered += last - pos;
        }
    }
    FRAG_COPY(data + off, p + hl, n);
    if (!f->hl || !f->end || f->covered != f->end) return 0;
    unsigned char *ip = data - f->hl;
    put16(ip + 2, f->hl + f->end);
    put16(ip + 6, 0);
    put16(ip + 10, 0);                  /* caller recomputes the header checksum */
    f->until = 0;
    return ip;
}

#endif
