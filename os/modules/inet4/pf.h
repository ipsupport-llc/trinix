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
    int used, proto, dir, nat, ifindex, next;   /* next: the hash chain, an index + 1 */
    long lan_a, lan_p, gwy_a, gwy_p, ext_a, ext_p;
    int st_src, st_dst;                  /* TCP: the initiator's side, the other's */
    long created, expire, packets, bytes;
};
static struct pf_set *pf_sets;           /* two: the active one and the one being loaded */
static int pf_cur;
static struct pf_state_k *pf_st;
static int pf_head[PF_HASH];
static int pf_enabled, pf_nstates;
static long pf_since, pf_next_port = PF_PORT_LO, pf_pframes, pf_sframes;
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

/* ---- states ---- */

static int pf_hash(long a, long p, int proto) { return (int)((a % 65521 + p * 31 + proto * 7) % PF_HASH); }

enum { PF_LAN_EXT = 1, PF_EXT_GWY, PF_EXT_LAN, PF_GWY_EXT };

/* A state is bound to the direction it was made in (pf's): a packet the
 * way its first one went matches it in that direction only, an answer in
 * the other. So a forwarded connection has two, one where it came in
 * and one where it left, and each translates on its own interface. */
static int pf_way(struct pf_state_k *s, int form, int dir)
{
    int orig = form == PF_LAN_EXT || form == PF_GWY_EXT;
    if (s->nat == 2) orig = !orig;      /* a redirect: ext began it */
    return dir < 0 || orig == (dir == s->dir);
}

/* the state of a packet (src, sport, dst, dport) going dir (-1: either)
 * and the form it has */
static struct pf_state_k *pf_find(int proto, long src, long sport, long dst, long dport, int dir, int *form)
{
    for (int i = pf_head[pf_hash(dst, dport, proto)]; i; i = pf_st[i - 1].next) {
        struct pf_state_k *s = &pf_st[i - 1];
        if (s->proto != proto || s->ext_a != dst || s->ext_p != dport) continue;
        if (s->lan_a == src && s->lan_p == sport && pf_way(s, PF_LAN_EXT, dir)) { *form = PF_LAN_EXT; return s; }
        if (s->gwy_a == src && s->gwy_p == sport && pf_way(s, PF_GWY_EXT, dir)) { *form = PF_GWY_EXT; return s; }
    }
    for (int i = pf_head[pf_hash(src, sport, proto)]; i; i = pf_st[i - 1].next) {
        struct pf_state_k *s = &pf_st[i - 1];
        if (s->proto != proto || s->ext_a != src || s->ext_p != sport) continue;
        if (s->gwy_a == dst && s->gwy_p == dport && pf_way(s, PF_EXT_GWY, dir)) { *form = PF_EXT_GWY; return s; }
        if (s->lan_a == dst && s->lan_p == dport && pf_way(s, PF_EXT_LAN, dir)) { *form = PF_EXT_LAN; return s; }
    }
    return 0;
}

static void pf_unlink(int idx)
{
    struct pf_state_k *s = &pf_st[idx];
    int h = pf_hash(s->ext_a, s->ext_p, s->proto);
    if (pf_head[h] == idx + 1) pf_head[h] = s->next;
    else
        for (int i = pf_head[h]; i; i = pf_st[i - 1].next)
            if (pf_st[i - 1].next == idx + 1) { pf_st[i - 1].next = s->next; break; }
    s->used = 0;
    pf_nstates--;
    pfs.removals++;
}

static void pf_expire(long now)
{
    if (!pf_st) return;
    for (int i = 0; i < PF_NSTATES; i++)
        if (pf_st[i].used && pf_st[i].expire <= now) pf_unlink(i);
}

static long pf_timeout(struct pf_state_k *s)
{
    if (s->proto == IPPROTO_TCP) {
        if (s->st_src == PF_TCPS_CLOSED || s->st_dst == PF_TCPS_CLOSED) return 10000;
        if (s->st_src >= PF_TCPS_FIN && s->st_dst >= PF_TCPS_FIN) return 60000;
        if (s->st_src >= PF_TCPS_FIN || s->st_dst >= PF_TCPS_FIN) return 60000;
        if (s->st_src == PF_TCPS_EST && s->st_dst == PF_TCPS_EST) return 86400000;
        return 30000;
    }
    if (s->proto == IPPROTO_UDP) return s->st_dst ? 60000 : 30000;
    if (s->proto == IPPROTO_ICMP) return 20000;
    return 60000;
}

/* a packet of state s: from the initiator (forms lan->ext and
 * gwy->ext) or from the other side */
static void pf_update(struct pf_state_k *s, struct pf_pkt *k, int form)
{
    int from_init = form == PF_LAN_EXT || form == PF_GWY_EXT;
    if (s->nat == 2) from_init = !from_init;       /* a redirect: ext started it */
    int *me = from_init ? &s->st_src : &s->st_dst, *peer = from_init ? &s->st_dst : &s->st_src;
    if (s->proto == IPPROTO_TCP) {
        if (k->flags & 4) *me = *peer = PF_TCPS_CLOSED;                  /* RST */
        else if (k->flags & 1) { if (*me < PF_TCPS_FIN) *me = PF_TCPS_FIN; }
        else if (k->flags & 2) { if (*me < PF_TCPS_SYN) *me = PF_TCPS_SYN; }
        else if ((k->flags & 16) && *me < PF_TCPS_EST && *peer >= PF_TCPS_SYN) {
            *me = PF_TCPS_EST;
            if (*peer == PF_TCPS_SYN) *peer = PF_TCPS_EST;
        }
        if ((k->flags & 18) == 18 && *peer >= PF_TCPS_SYN && *peer < PF_TCPS_EST) *me = PF_TCPS_SYN;
    } else if (!from_init) *me = 1;
    s->packets++;
    s->bytes += k->tot;
    s->expire = clock_ms() + pf_timeout(s);
}

static struct pf_state_k *pf_insert(int proto, int dir, int nat, int ifindex,
                                    long lan_a, long lan_p, long gwy_a, long gwy_p, long ext_a, long ext_p)
{
    long now = clock_ms();
    int free = -1;
    static int hint;                     /* where the last free slot was: the search starts there */
    for (int pass = 0; pass < 2 && free < 0; pass++) {
        if (pass) pf_expire(now);
        for (int k = 0; k < PF_NSTATES; k++) {
            int i = (hint + k) % PF_NSTATES;
            if (!pf_st[i].used) { free = i; hint = i + 1; break; }
        }
    }
    if (free < 0) { pfs.state_limit++; return 0; }
    struct pf_state_k *s = &pf_st[free];
    s->used = 1;
    s->proto = proto;
    s->dir = dir;
    s->nat = nat;
    s->ifindex = ifindex;
    s->lan_a = lan_a; s->lan_p = lan_p;
    s->gwy_a = gwy_a; s->gwy_p = gwy_p;
    s->ext_a = ext_a; s->ext_p = ext_p;
    s->st_src = s->st_dst = PF_TCPS_NONE;
    s->created = now;
    s->packets = s->bytes = 0;
    int h = pf_hash(ext_a, ext_p, proto);
    s->next = pf_head[h];
    pf_head[h] = free + 1;
    pf_nstates++;
    pfs.inserts++;
    return s;
}

/* a free source port (or echo identifier) on gwy toward ext */
static long pf_port(int proto, long gwy, long ext, long ext_p, long lo, long hi)
{
    if (lo <= 0 || hi < lo) { lo = PF_PORT_LO; hi = PF_PORT_HI; }
    long span = hi - lo + 1;
    for (long n = 0; n < span && n < 4096; n++) {
        long p = lo + (pf_next_port + n) % span;
        int f;
        if (!pf_find(proto, gwy, p, ext, ext_p, -1, &f)) { pf_next_port = (pf_next_port + n + 1) % span; return p; }
    }
    return -1;
}

/* rewrite by state s: on its interface, outbound lan->ext and inbound ext->gwy */
static void pf_translate(struct pf_state_k *s, struct pf_pkt *k, int form, int dir, int ifindex)
{
    if (!s->nat || s->ifindex != ifindex) return;
    if (dir == PF_OUT && form == PF_LAN_EXT) {
        pf_set_addr(k, 0, s->gwy_a);
        pf_set_port(k, 0, s->gwy_p);
    } else if (dir == PF_IN && form == PF_EXT_GWY) {
        pf_set_addr(k, 1, s->lan_a);
        pf_set_port(k, 1, s->lan_p);
    }
}

/* ---- ICMP errors about a state's packets ---- */

static long pf_sum(u8 *p, long n)
{
    return net_csum_fold(net_csum(p, n, 0));
}

/* An ICMP error quotes a header and 8 bytes of what it is about: the
 * packet as it was when it met trouble, going the other way. 1 when
 * that packet is of a state (the error then passes), with the quote and
 * the error translated on the state's interface. */
static int pf_icmp_error(struct pf_pkt *k, int dir, int ifindex)
{
    u8 *q = k->l4 + 8;                  /* the quoted header */
    long qn = k->l4len - 8;
    if (qn < 28 || q[0] / 16 != 4) return 0;
    long qhl = q[0] % 16 * 4;
    if (qhl < 20 || qn < qhl + 8) return 0;
    int proto = q[9];
    u8 *ql4 = q + qhl;
    long qsrc = get32(q + 12), qdst = get32(q + 16), qsp = 0, qdp = 0;
    if (proto == IPPROTO_TCP || proto == IPPROTO_UDP) { qsp = get16(ql4); qdp = get16(ql4 + 2); }
    else if (proto == IPPROTO_ICMP) {
        if (ql4[0] == 8) qsp = get16(ql4 + 4);
        else if (ql4[0] == 0) qdp = get16(ql4 + 4);
        else return 0;
    } else return 0;
    int form;
    struct pf_state_k *s = pf_find(proto, qsrc, qsp, qdst, qdp, dir == PF_IN ? PF_OUT : PF_IN, &form);
    if (!s) return 0;
    s->expire = clock_ms() + pf_timeout(s);
    if (!s->nat || s->ifindex != ifindex) return 1;
    /* inbound: about our translated packet gwy->ext, so back to lan;
     * outbound: a lan host about ext->lan, so lan becomes gwy */
    long na, np, oldp;
    int at;                               /* 12: the quote's source, 16: its destination */
    if (dir == PF_IN && form == PF_GWY_EXT) { na = s->lan_a; np = s->lan_p; at = 12; oldp = qsp; }
    else if (dir == PF_OUT && form == PF_EXT_LAN) { na = s->gwy_a; np = s->gwy_p; at = 16; oldp = qdp; }
    else return 1;
    long olda = get32(q + at);
    put32(q + at, na);
    put16(q + 10, 0);
    put16(q + 10, pf_sum(q, qhl));
    if (proto == IPPROTO_TCP || proto == IPPROTO_UDP) {
        put16(ql4 + (at == 12 ? 0 : 2), np);
        if (proto == IPPROTO_UDP && get16(ql4 + 6)) {
            long c = pf_cks16(pf_cks32(get16(ql4 + 6), olda, na), oldp, np);
            put16(ql4 + 6, c ? c : 65535);
        }
    } else {                              /* the quoted echo's identifier and checksum */
        put16(ql4 + 4, np);
        put16(ql4 + 2, pf_cks16(get16(ql4 + 2), oldp, np));
    }
    put16(k->l4 + 2, 0);                  /* the error's own checksum covers the quote */
    put16(k->l4 + 2, pf_sum(k->l4, k->l4len));
    pf_set_addr(k, at == 12 ? 1 : 0, na);
    return 1;
}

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
        r->evaluations++;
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
        r->evaluations++;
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

/* PF_PASS or PF_BLOCK for packet p (n bytes) at interface ifindex,
 * going dir; a NAT may rewrite it in place */
static int pf_test(int dir, int ifindex, u8 *p, long n)
{
    struct pf_pkt k;
    if (!pf_enabled || is_lo(ifindex) || ifindex < 1 || ifindex > NNETDEV || PF_ACTIVE->skip[ifindex])
        return PF_PASS;
    if (pf_parse(p, n, &k) < 0) { pfs.short_packets++; pfs.blocked++; return PF_BLOCK; }
    if (dir == PF_IN) { pfs.packets_in++; pfs.bytes_in += k.tot; }
    else { pfs.packets_out++; pfs.bytes_out += k.tot; }
    pfs.searches++;
    if (k.icmp_err && pf_icmp_error(&k, dir, ifindex)) { pfs.passed++; return PF_PASS; }
    int form;
    struct pf_state_k *s = pf_find(k.proto, k.src, k.sport, k.dst, k.dport, dir, &form);
    if (s) {
        pf_update(s, &k, form);
        pf_translate(s, &k, form, dir, ifindex);
        pfs.passed++;
        return PF_PASS;
    }
    /* a translation rule, then the filter on the translated packet */
    struct pf_rule_k *tr = pf_first(dir == PF_OUT ? PF_LIST_NAT : PF_LIST_RDR, &k, dir, ifindex);
    long na = 0, np = 0;
    struct pf_pkt t = k;
    if (tr) {
        na = pf_to_addr(tr);
        if (!na) { pfs.translate_fail++; pfs.blocked++; return PF_BLOCK; }
        if (tr->action == PF_NAT) {
            np = k.sport;
            if (k.proto == IPPROTO_TCP || k.proto == IPPROTO_UDP || (k.proto == IPPROTO_ICMP && k.icmp_type == 8))
                np = pf_port(k.proto, na, k.dst, k.dport, tr->to_port_lo, tr->to_port_hi);
            if (np < 0) { pfs.translate_fail++; pfs.blocked++; return PF_BLOCK; }
            t.src = na;
            t.sport = np;
        } else {
            np = tr->to_port_lo > 0 ? tr->to_port_lo + (tr->dport_lo <= tr->dport_hi ? k.dport - tr->dport_lo : 0) : k.dport;
            if (np > 65535) np = tr->to_port_lo;
            t.dst = na;
            t.dport = np;
        }
        tr->packets++;
        tr->bytes += k.tot;
    }
    struct pf_rule_k *fr = pf_filter(&t, dir, ifindex);
    if (fr) { fr->packets++; fr->bytes += k.tot; }
    pfs.matched += fr != 0;
    if (fr && fr->action == PF_BLOCK) {
        if (fr->ret || PF_ACTIVE->block_return) pf_return(&k, ifindex);
        pfs.blocked++;
        return PF_BLOCK;
    }
    if (tr || (fr && fr->keep)) {
        int kind = !tr ? 0 : tr->action == PF_NAT ? 1 : 2;
        if (kind == 2)
            s = pf_insert(k.proto, dir, 2, ifindex, na, np, k.dst, k.dport, k.src, k.sport);
        else
            s = pf_insert(k.proto, dir, kind, ifindex, k.src, k.sport, kind ? na : k.src, kind ? np : k.sport,
                          k.dst, k.dport);
        if (!s) { pfs.blocked++; return PF_BLOCK; }
        if (fr) fr->states++;
        if (tr) tr->states++;
        form = kind == 2 ? PF_EXT_GWY : PF_LAN_EXT;
        pf_update(s, &k, form);
        pf_translate(s, &k, form, dir, ifindex);
    }
    pfs.passed++;
    return PF_PASS;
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
