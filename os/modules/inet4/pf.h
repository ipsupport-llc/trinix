/* inet4/pf.h - the packet filter and NAT (included by inet4.c after
 * tcp.h; docs/NET.md "Packet filter", pf.conf(5), pfctl(8)).
 *
 * pf_test(dir, ifindex, packet) is asked about every IPv4 packet that
 * arrives on an interface (ip_rx, before it is delivered or forwarded)
 * and every one that leaves (ip_send_on for our own, ip_forward for the
 * forwarded), except on lo and the interfaces of `set skip on`. Order:
 *
 *   1. A state that matches passes the packet at once (and translates it
 *      when the state is a NAT's and this is its interface).
 *   2. Outbound, the first nat rule that matches translates the source;
 *      inbound, the first rdr rule the destination.
 *   3. The filter rules, on the packet as translated: the last rule
 *      that matches decides, or the first `quick` one; no match passes.
 *   4. pass with keep state (the default for pass), or any translation,
 *      makes a state: later packets of the connection, both ways, take
 *      step 1 and are not filtered again.
 *
 * A state holds three endpoints (address, port): lan, the inside one;
 * gwy, what the outside sees (lan's translation, or for rdr the address
 * it was sent to); ext, the outside one. Without translation gwy is lan.
 * A packet matches a state in one of four forms: lan->ext (from the
 * inside, not yet translated), ext->gwy (from the outside, not yet
 * translated), ext->lan and gwy->ext (already translated). Translation
 * happens only on the state's interface: outbound lan->ext becomes
 * gwy->ext, inbound ext->gwy becomes ext->lan. An ICMP error carries the
 * header of the packet it is about; when that one belongs to a state the
 * error passes, and on the state's interface both the error's address
 * and the quoted header are translated back (or forth).
 *
 * For ICMP echo the "port" is the identifier (a source NAT gives it a
 * fresh one, as it gives TCP and UDP a fresh port from 50001-65535).
 * States expire as pf's do: TCP opening 30 s, established 24 h, closing
 * 60 s, after a RST 10 s; UDP 30 s one way, 60 s once answered; ICMP
 * 20 s; others 60 s. TCP sequence numbers are not tracked. Fragments are
 * reassembled before pf sees them (ip_rx), as pf's scrub does. Only
 * arithmetic on values: the code runs on trivm as well. */

#define PF_NRULES 256                   /* in a set: filter, nat and rdr together */
/* a router's table: a browser opens dozens of connections, a speed test
 * hundreds; 2048 filled up on the board (some 100 bytes a state) */
#ifdef __riscv
#define PF_NSTATES 16384
#else
#define PF_NSTATES 4096
#endif
#define PF_HASH 4093
#define PF_PORT_LO 50001                /* source NAT's ports */
#define PF_PORT_HI 65535

static int ifc_index(char *name);

struct pf_addr_k { int type, neg, ifindex; long addr, mask; };
struct pf_rule_k {
    int list, action, dir, quick, log, keep, ret, proto, ifindex, ifneg;
    struct pf_addr_k src, dst, to;
    long sport_lo, sport_hi, dport_lo, dport_hi, icmp_type, flags, flagmask, to_port_lo, to_port_hi;
    long evaluations, packets, bytes, states;
};
struct pf_set {
    int n, block_return;
    int skip[NNETDEV + 1];
    struct pf_rule_k r[PF_NRULES];
};
struct pf_state_k {
    long used;
    int proto, dir, nat, ifindex, next;   /* next: the hash chain, an index + 1 */
    long lan_a, lan_p, gwy_a, gwy_p, ext_a, ext_p;
    int st_src, st_dst;                  /* TCP: the initiator's side, the other's */
    long created, expire, packets, bytes;
};
static struct pf_set *pf_sets;           /* two: the active one and the one being loaded */
static int pf_cur;
static struct pf_state_k *pf_st;
static int pf_head[PF_HASH];
static int pf_enabled;
static long pf_nstates;
static long pf_since, pf_pframes, pf_sframes;
static struct pf_ioc_status pfs;

#define PF_ACTIVE (&pf_sets[pf_cur])
#define PF_LOADING (&pf_sets[1 - pf_cur])

/* a packet as pf reads it */
struct pf_pkt {
    u8 *ip, *l4;
    long hl, tot, l4len, src, dst, sport, dport;
    int proto, flags, icmp_type, icmp_err;
};

static int pf_tables(void)
{
    if (pf_sets) return 0;
    pf_pframes = frames_for(2 * sizeof(struct pf_set));
    pf_sframes = frames_for(PF_NSTATES * sizeof(struct pf_state_k));
    pf_sets = (struct pf_set *)frames_alloc((int)pf_pframes);
    pf_st = (struct pf_state_k *)frames_alloc((int)pf_sframes);
    if (!pf_sets || !pf_st) {
        if (pf_sets) frames_release(pf_sets, pf_pframes);
        if (pf_st) frames_release(pf_st, pf_sframes);
        pf_sets = 0;
        pf_st = 0;
        return -ENOMEM;
    }
    for (int i = 0; i < PF_HASH; i++) pf_head[i] = 0;
    pf_nstates = 0;
    return 0;
}

static void pf_tables_free(void)
{
    if (pf_sets) frames_release(pf_sets, pf_pframes);
    if (pf_st) frames_release(pf_st, pf_sframes);
    pf_sets = 0;
    pf_st = 0;
    pf_enabled = 0;
}

static int pf_parse(u8 *p, long n, struct pf_pkt *k)
{
    long hl = p[0] % 16 * 4, tot = get16(p + 2);
    if (n < 20 || hl < 20 || tot < hl || tot > n) return -1;
    k->ip = p;
    k->hl = hl;
    k->tot = tot;
    k->l4 = p + hl;
    k->l4len = tot - hl;
    k->proto = p[9];
    k->src = get32(p + 12);
    k->dst = get32(p + 16);
    k->sport = k->dport = 0;
    k->flags = 0;
    k->icmp_type = -1;
    k->icmp_err = 0;
    if (get16(p + 6) % 8192) return 0;  /* a later fragment: no header of its own */
    if (k->proto == IPPROTO_TCP || k->proto == IPPROTO_UDP) {
        if (k->l4len < (k->proto == IPPROTO_TCP ? 20 : 8)) return -1;
        k->sport = get16(k->l4);
        k->dport = get16(k->l4 + 2);
        if (k->proto == IPPROTO_TCP) k->flags = k->l4[13];
    } else if (k->proto == IPPROTO_ICMP) {
        if (k->l4len < 8) return -1;
        k->icmp_type = k->l4[0];
        if (k->icmp_type == 8) k->sport = get16(k->l4 + 4);           /* echo: the identifier */
        else if (k->icmp_type == 0) k->dport = get16(k->l4 + 4);
        else if (k->icmp_type == 3 || k->icmp_type == 4 || k->icmp_type == 5 ||
                 k->icmp_type == 11 || k->icmp_type == 12) k->icmp_err = 1;
    }
    return 0;
}

/* ---- checksums: one's complement updates (RFC 1624) ---- */

static long pf_cks16(long cks, long old, long new)
{
    long s = (65535 - cks) + (65535 - old) + new;
    while (s > 65535) s = s % 65536 + s / 65536;
    return 65535 - s;
}

static long pf_cks32(long cks, long old, long new)
{
    return pf_cks16(pf_cks16(cks, old / 65536, new / 65536), old % 65536, new % 65536);
}

/* the transport checksum at off (UDP's 0 means none) after a word or an address changed */
static void pf_fix_l4(struct pf_pkt *k, long old, long new, int is32)
{
    long at = k->proto == IPPROTO_TCP ? 16 : k->proto == IPPROTO_UDP ? 6 : -1;
    if (at < 0 || k->l4len < at + 2) return;
    long c = get16(k->l4 + at);
    if (k->proto == IPPROTO_UDP && c == 0) return;
    c = is32 ? pf_cks32(c, old, new) : pf_cks16(c, old, new);
    if (k->proto == IPPROTO_UDP && c == 0) c = 65535;
    put16(k->l4 + at, c);
}

static void pf_set_addr(struct pf_pkt *k, int dst, long a)
{
    long old = dst ? k->dst : k->src;
    if (old == a) return;
    put32(k->ip + (dst ? 16 : 12), a);
    if (k->proto == IPPROTO_TCP || k->proto == IPPROTO_UDP) pf_fix_l4(k, old, a, 1);   /* the pseudo-header */
    if (dst) k->dst = a; else k->src = a;
    ip_checksum(k->ip, k->hl);
}

static void pf_set_port(struct pf_pkt *k, int dst, long port)
{
    long old = dst ? k->dport : k->sport;
    if (old == port) return;
    if (k->proto == IPPROTO_ICMP) {      /* the echo identifier, under the ICMP checksum */
        put16(k->l4 + 4, port);
        put16(k->l4 + 2, pf_cks16(get16(k->l4 + 2), old, port));
    } else {
        put16(k->l4 + (dst ? 2 : 0), port);
        pf_fix_l4(k, old, port, 0);
    }
    if (dst) k->dport = port; else k->sport = port;
}

#include "pf_state.h"

/* ---- rules ---- */

static int pf_addr_match(struct pf_addr_k *a, long x)
{
    int m = 1;
    struct ifc *c = a->ifindex > 0 ? &ifc[a->ifindex] : 0;
    if (a->type == PF_ADDR_MASK) m = netpart(x, a->mask) == a->addr;
    else if (a->type == PF_ADDR_IF) m = c && c->addr && x == c->addr;
    else if (a->type == PF_ADDR_IFNET) m = c && c->addr && netpart(x, c->mask) == netpart(c->addr, c->mask);
    return a->neg ? !m : m;
}

static int pf_match(struct pf_rule_k *r, struct pf_pkt *k, int dir, int ifindex)
{
    if (r->dir && r->dir != dir) return 0;
    if (r->ifindex) {
        int on = r->ifindex == ifindex;
        if (r->ifneg ? on : !on) return 0;
    }
    if (r->proto && r->proto != k->proto) return 0;
    if (!pf_addr_match(&r->src, k->src) || !pf_addr_match(&r->dst, k->dst)) return 0;
    if (r->sport_lo <= r->sport_hi && (k->sport < r->sport_lo || k->sport > r->sport_hi)) return 0;
    if (r->dport_lo <= r->dport_hi && (k->dport < r->dport_lo || k->dport > r->dport_hi)) return 0;
    if (r->icmp_type >= 0 && (k->proto != IPPROTO_ICMP || k->icmp_type != r->icmp_type)) return 0;
    if (r->flagmask && (k->proto != IPPROTO_TCP || (k->flags & r->flagmask) != r->flags)) return 0;
    return 1;
}

/* nat and rdr: the first rule of the list that matches */
static struct pf_rule_k *pf_first(int list, struct pf_pkt *k, int dir, int ifindex)
{
    struct pf_set *set = PF_ACTIVE;
    for (int i = 0; i < set->n; i++) {
        struct pf_rule_k *r = &set->r[i];
        if (r->list != list) continue;
        net_add(&r->evaluations, 1);
        if (pf_match(r, k, dir, ifindex)) return r;
    }
    return 0;
}

/* the filter: the last rule that matches, or the first quick one */
static struct pf_rule_k *pf_filter(struct pf_pkt *k, int dir, int ifindex)
{
    struct pf_set *set = PF_ACTIVE;
    struct pf_rule_k *last = 0;
    for (int i = 0; i < set->n; i++) {
        struct pf_rule_k *r = &set->r[i];
        if (r->list != PF_LIST_FILTER) continue;
        net_add(&r->evaluations, 1);
        if (!pf_match(r, k, dir, ifindex)) continue;
        last = r;
        if (r->quick) break;
    }
    return last;
}

static void icmp_error(int ifindex, u8 *ip, long type, long code, long mtu);
static int icmp_error_ok(u8 *p, long hl, long tot);
static void tcp_rst_reply(long src, long dst, u8 *p, long n, long dlen);

/* block return: a RST for TCP, port unreachable for UDP, prohibited for
 * the rest; never about an ICMP error, nor for a packet of our own */
static void pf_return(struct pf_pkt *k, int ifindex)
{
    if (is_local(k->src) || !icmp_error_ok(k->ip, k->hl, k->tot)) return;
    if (k->proto == IPPROTO_TCP) {
        long hl = k->l4[12] / 16 * 4;
        if (hl >= 20 && hl <= k->l4len) tcp_rst_reply(k->src, k->dst, k->l4, hl, k->l4len - hl);
    } else icmp_error(ifindex, k->ip, 3, k->proto == IPPROTO_UDP ? 3 : 13, 0);
}

static long pf_to_addr(struct pf_rule_k *r)
{
    if (r->to.type == PF_ADDR_IF) return r->to.ifindex > 0 ? ifc[r->to.ifindex].addr : 0;
    return r->to.addr;
}

/* Keep the lookup and insertion in the same critical section.
 * If a new translation needs a third shard, take the ordered set
 * again and repeat the lookup before choosing a port. */
static int pf_decide(struct pf_pair *pair, struct pf_pkt *packet, int dir, int ifindex, int *reply)
{
    struct pf_pkt k = *packet;
    struct pf_rule_k *tr = 0;
    long gwy = k.src;
    for (;;) {
        pf_take(pair, k.src, k.dst, gwy);
        int form;
        struct pf_state_k *s = pf_find(k.proto, k.src, k.sport, k.dst, k.dport, dir, &form);
        if (s) {
            pf_update(s, &k, form);
            pf_translate(s, &k, form, dir, ifindex);
            net_add(&pfs.passed, 1);
            return PF_PASS;
        }
        if (tr) break;
        tr = pf_first(dir == PF_OUT ? PF_LIST_NAT : PF_LIST_RDR, &k, dir, ifindex);
        if (!tr || tr->action != PF_NAT) break;
        gwy = pf_to_addr(tr);
        if (shard(gwy) == shard(k.src) || shard(gwy) == shard(k.dst)) break;
        pf_release(pair);
    }
    int form;
    struct pf_state_k *s;
    long na = 0, np = 0;
    struct pf_pkt t = k;
    if (tr) {
        na = pf_to_addr(tr);
        if (!na) { net_add(&pfs.translate_fail, 1); net_add(&pfs.blocked, 1); return PF_BLOCK; }
        if (tr->action == PF_NAT) {
            np = k.sport;
            if (k.proto == IPPROTO_TCP || k.proto == IPPROTO_UDP || (k.proto == IPPROTO_ICMP && k.icmp_type == 8))
                np = pf_port(k.proto, na, k.dst, k.dport, tr->to_port_lo, tr->to_port_hi);
            if (np < 0) { net_add(&pfs.translate_fail, 1); net_add(&pfs.blocked, 1); return PF_BLOCK; }
            t.src = na;
            t.sport = np;
        } else {
            np = tr->to_port_lo > 0 ? tr->to_port_lo + (tr->dport_lo <= tr->dport_hi ? k.dport - tr->dport_lo : 0) : k.dport;
            if (np > 65535) np = tr->to_port_lo;
            t.dst = na;
            t.dport = np;
        }
        net_add(&tr->packets, 1);
        net_add(&tr->bytes, k.tot);
    }
    struct pf_rule_k *fr = pf_filter(&t, dir, ifindex);
    if (fr) { net_add(&fr->packets, 1); net_add(&fr->bytes, k.tot); }
    net_add(&pfs.matched, fr != 0);
    if (fr && fr->action == PF_BLOCK) {
        if (fr->ret || PF_ACTIVE->block_return) *reply = 1;
        net_add(&pfs.blocked, 1);
        return PF_BLOCK;
    }
    if (tr || (fr && fr->keep)) {
        int kind = !tr ? 0 : tr->action == PF_NAT ? 1 : 2;
        if (kind == 2)
            s = pf_insert(k.proto, dir, 2, ifindex, na, np, k.dst, k.dport, k.src, k.sport);
        else
            s = pf_insert(k.proto, dir, kind, ifindex, k.src, k.sport, kind ? na : k.src, kind ? np : k.sport,
                          k.dst, k.dport);
        if (!s) { net_add(&pfs.blocked, 1); return PF_BLOCK; }
        if (fr) net_add(&fr->states, 1);
        if (tr) net_add(&tr->states, 1);
        form = kind == 2 ? PF_EXT_GWY : PF_LAN_EXT;
        pf_update(s, &k, form);
        pf_translate(s, &k, form, dir, ifindex);
    }
    net_add(&pfs.passed, 1);
    return PF_PASS;
}

/* PF_PASS or PF_BLOCK for packet p (n bytes) at interface ifindex,
 * going dir; a NAT may rewrite it in place */
static int pf_test(int dir, int ifindex, u8 *p, long n)
{
    struct pf_pkt k;
    if (!pf_enabled || is_lo(ifindex) || ifindex < 1 || ifindex > NNETDEV || PF_ACTIVE->skip[ifindex])
        return PF_PASS;
    if (pf_parse(p, n, &k) < 0) { net_add(&pfs.short_packets, 1); net_add(&pfs.blocked, 1); return PF_BLOCK; }
    if (dir == PF_IN) { net_add(&pfs.packets_in, 1); net_add(&pfs.bytes_in, k.tot); }
    else { net_add(&pfs.packets_out, 1); net_add(&pfs.bytes_out, k.tot); }
    net_add(&pfs.searches, 1);
    if (k.icmp_err && pf_icmp_error(&k, dir, ifindex)) { net_add(&pfs.passed, 1); return PF_PASS; }
    struct pf_pair pair;
    int reply = 0;
    int result = pf_decide(&pair, &k, dir, ifindex, &reply);
    pf_release(&pair);
    if (reply) pf_return(&k, ifindex);
    return result;
}

/* ---- the ioctls of pfctl(8) ---- */

static int pf_addr_in(struct pf_addr_k *a, struct pf_ioc_addr *u)
{
    a->type = (int)u->type;
    a->neg = u->neg != 0;
    a->ifindex = 0;
    a->addr = a->mask = 0;
    u->ifname[sizeof u->ifname - 1] = 0;
    if (a->type == PF_ADDR_MASK) {
        if (!mask_ok(u->mask) || u->addr < 0 || u->addr > BCAST) return -EINVAL;
        a->mask = u->mask;
        a->addr = netpart(u->addr, u->mask);
    } else if (a->type == PF_ADDR_IF || a->type == PF_ADDR_IFNET) {
        a->ifindex = ifc_index(u->ifname);
        if (!a->ifindex) a->ifindex = -1;  /* not there now: matches nothing */
    } else if (a->type != PF_ADDR_ANY) return -EINVAL;
    return 0;
}

static void pf_addr_out(struct pf_ioc_addr *u, struct pf_addr_k *a)
{
    u->type = a->type;
    u->neg = a->neg;
    u->addr = a->addr;
    u->mask = a->mask;
    u->ifname[0] = 0;
    struct netdev *d = a->ifindex > 0 ? netdev_get(a->ifindex) : 0;
    if (d) safestrcpy(u->ifname, d->name, sizeof u->ifname);
}

static int pf_port_ok(long lo, long hi) { return lo > hi || (lo >= 0 && hi <= 65535); }

static int pf_rule_in(struct pf_rule_k *r, struct pf_ioc_rule *u)
{
    if (u->list < PF_LIST_FILTER || u->list > PF_LIST_RDR || u->dir < PF_INOUT || u->dir > PF_OUT) return -EINVAL;
    if ((u->list == PF_LIST_FILTER) != (u->action == PF_PASS || u->action == PF_BLOCK)) return -EINVAL;
    if ((u->list == PF_LIST_NAT && u->action != PF_NAT) || (u->list == PF_LIST_RDR && u->action != PF_RDR)) return -EINVAL;
    if (u->proto < 0 || u->proto > 255 || !pf_port_ok(u->sport_lo, u->sport_hi) || !pf_port_ok(u->dport_lo, u->dport_hi) ||
        u->icmp_type < -1 || u->icmp_type > 255 || u->to_port_lo < 0 || u->to_port_hi > 65535)
        return -EINVAL;
    kmemset((char *)r, 0, sizeof *r);
    r->list = (int)u->list;
    r->action = (int)u->action;
    r->dir = (int)(u->list == PF_LIST_NAT ? PF_OUT : u->list == PF_LIST_RDR ? PF_IN : u->dir);
    r->quick = u->quick != 0;
    r->log = u->log != 0;
    r->keep = u->keep != 0;
    r->ret = u->ret != 0;
    r->proto = (int)u->proto;
    u->ifname[sizeof u->ifname - 1] = 0;
    r->ifindex = u->ifname[0] ? ifc_index(u->ifname) : 0;
    if (u->ifname[0] && !r->ifindex) r->ifindex = -1;
    r->ifneg = u->ifneg != 0;
    if (u->list != PF_LIST_FILTER && (!u->ifname[0] || r->ifneg)) return -EINVAL;   /* nat/rdr on one interface */
    int e;
    if ((e = pf_addr_in(&r->src, &u->src)) < 0 || (e = pf_addr_in(&r->dst, &u->dst)) < 0) return e;
    if (u->list != PF_LIST_FILTER) {
        if ((e = pf_addr_in(&r->to, &u->to)) < 0) return e;
        if (r->to.type == PF_ADDR_ANY || r->to.type == PF_ADDR_IFNET || r->to.neg ||
            (r->to.type == PF_ADDR_MASK && r->to.mask != BCAST)) return -EINVAL;   /* one address */
    }
    r->sport_lo = u->sport_lo; r->sport_hi = u->sport_hi;
    r->dport_lo = u->dport_lo; r->dport_hi = u->dport_hi;
    r->icmp_type = u->icmp_type;
    r->flags = u->flags;
    r->flagmask = u->flagmask;
    r->to_port_lo = u->to_port_lo;
    r->to_port_hi = u->to_port_hi;
    if (r->to_port_lo > r->to_port_hi && r->to_port_hi) return -EINVAL;
    return 0;
}

static void pf_rule_out(struct pf_ioc_rule *u, struct pf_rule_k *r)
{
    long nr = u->nr;
    kmemset((char *)u, 0, sizeof *u);
    u->nr = nr;
    u->list = r->list;
    u->action = r->action;
    u->dir = r->dir;
    u->quick = r->quick;
    u->log = r->log;
    u->keep = r->keep;
    u->ret = r->ret;
    u->proto = r->proto;
    u->ifneg = r->ifneg;
    struct netdev *d = r->ifindex > 0 ? netdev_get(r->ifindex) : 0;
    if (d) safestrcpy(u->ifname, d->name, sizeof u->ifname);
    else if (r->ifindex < 0) safestrcpy(u->ifname, "?", sizeof u->ifname);
    pf_addr_out(&u->src, &r->src);
    pf_addr_out(&u->dst, &r->dst);
    pf_addr_out(&u->to, &r->to);
    u->sport_lo = r->sport_lo; u->sport_hi = r->sport_hi;
    u->dport_lo = r->dport_lo; u->dport_hi = r->dport_hi;
    u->icmp_type = r->icmp_type;
    u->flags = r->flags;
    u->flagmask = r->flagmask;
    u->to_port_lo = r->to_port_lo;
    u->to_port_hi = r->to_port_hi;
    u->evaluations = r->evaluations;
    u->packets = r->packets;
    u->bytes = r->bytes;
    u->states = r->states;
}

static void pf_clear_states(void)
{
    if (!pf_st) return;
    for (int i = 0; i < PF_NSTATES; i++) pf_st[i].used = 0;
    for (int i = 0; i < PF_HASH; i++) pf_head[i] = 0;
    pfs.removals += pf_nstates;
    pf_nstates = 0;
}

static int pf_count(struct pf_set *set, int list)
{
    int n = 0;
    for (int i = 0; i < set->n; i++) n += set->r[i].list == list;
    return n;
}

static int pf_is_ioctl(long req) { return req >= SIOCPFSTART && req <= SIOCPFSETOPT; }

static long pf_ioctl(long req, long va)
{
    if (cur->uid != 0 || jailed()) return -EPERM;
    int e = pf_tables();
    if (e < 0) return e;
    if (req == SIOCPFSTART) {
        if (!pf_enabled) { pf_enabled = 1; pf_since = clock_ms(); }
        return 0;
    }
    if (req == SIOCPFSTOP) { pf_enabled = 0; return 0; }
    if (req == SIOCPFBEGIN) {
        struct pf_set *s = PF_LOADING;
        s->n = 0;
        s->block_return = 0;
        for (int i = 0; i <= NNETDEV; i++) s->skip[i] = 0;
        return 0;
    }
    if (req == SIOCPFCOMMIT) { pf_cur = 1 - pf_cur; return 0; }
    if (req == SIOCPFCLRSTATES) { pf_clear_states(); return 0; }
    if (req == SIOCPFADD) {
        struct pf_ioc_rule u;
        struct pf_set *s = PF_LOADING;
        if (copyin(cur, (char *)&u, va, sizeof u) < 0) return -EFAULT;
        if (s->n >= PF_NRULES) return -ENOSPC;
        if ((e = pf_rule_in(&s->r[s->n], &u)) < 0) return e;
        s->n++;
        return 0;
    }
    if (req == SIOCPFSETOPT) {
        struct pf_ioc_opt o;
        struct pf_set *s = PF_LOADING;
        if (copyin(cur, (char *)&o, va, sizeof o) < 0) return -EFAULT;
        s->block_return = o.block_return != 0;
        for (int i = 0; i < 4; i++) {
            o.skip[i][15] = 0;
            int x = o.skip[i][0] ? ifc_index(o.skip[i]) : 0;
            if (x > 0 && x <= NNETDEV) s->skip[x] = 1;
        }
        return 0;
    }
    if (req == SIOCPFGETRULE) {
        struct pf_ioc_rule u;
        if (copyin(cur, (char *)&u, va, sizeof u) < 0) return -EFAULT;
        struct pf_set *s = PF_ACTIVE;
        long k = u.nr;
        for (int i = 0; i < s->n; i++) {
            if (s->r[i].list != u.list || k--) continue;
            pf_rule_out(&u, &s->r[i]);
            return copyout(cur, va, (char *)&u, sizeof u) < 0 ? -EFAULT : 0;
        }
        return -ENOENT;
    }
    if (req == SIOCPFGETSTATE) {
        struct pf_ioc_state u;
        if (copyin(cur, (char *)&u, va, sizeof u) < 0) return -EFAULT;
        /* nr is a slot, not a count: a state that expires between two
         * calls then cannot shift the rest and hide one from the list */
        long now = clock_ms();
        for (long i = u.nr < 0 ? PF_NSTATES : u.nr; i < PF_NSTATES; i++) {
            struct pf_state_k *st = &pf_st[i];
            if (!st->used || st->expire <= now) continue;
            kmemset((char *)&u, 0, sizeof u);
            u.nr = i + 1;
            u.proto = st->proto;
            u.dir = st->dir;
            u.nat = st->nat;
            u.lan_addr = st->lan_a; u.lan_port = st->lan_p;
            u.gwy_addr = st->gwy_a; u.gwy_port = st->gwy_p;
            u.ext_addr = st->ext_a; u.ext_port = st->ext_p;
            u.src_state = st->st_src;
            u.dst_state = st->st_dst;
            u.age = (now - st->created) / 1000;
            u.expire = (st->expire - now) / 1000;
            u.packets = st->packets;
            u.bytes = st->bytes;
            struct netdev *d = netdev_get(st->ifindex);
            if (d) safestrcpy(u.ifname, d->name, sizeof u.ifname);
            return copyout(cur, va, (char *)&u, sizeof u) < 0 ? -EFAULT : 0;
        }
        return -ENOENT;
    }
    if (req == SIOCPFSTATUS) {
        pfs.enabled = pf_enabled;
        pfs.since = pf_enabled ? (clock_ms() - pf_since) / 1000 : 0;
        pfs.states = pf_nstates;
        pfs.max_states = PF_NSTATES;
        pfs.rules = pf_count(PF_ACTIVE, PF_LIST_FILTER);
        pfs.nat_rules = pf_count(PF_ACTIVE, PF_LIST_NAT);
        pfs.rdr_rules = pf_count(PF_ACTIVE, PF_LIST_RDR);
        return copyout(cur, va, (char *)&pfs, sizeof pfs) < 0 ? -EFAULT : 0;
    }
    return -ENOTTY;
}
