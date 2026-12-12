/* State lookup and translation, included by pf.h. */
/* ---- states ---- */

/* The external address decides the shard, the port the chain
 * within it. Either endpoint can be external. NAT port selection
 * also checks the reverse tuple using the gateway address. */
#define NSHARD 32
static long pf_locks[NSHARD], pf_next[NSHARD], hints[NSHARD];
static int shard(long a) { return (a % 65521) % NSHARD; }

static int pf_hash(long a, long p, int proto)
{
    return shard(a) + NSHARD * ((a % 65521 + p * 31 + proto * 7) % (PF_HASH / NSHARD));
}

struct pf_pair { int a, b, c; };

static void pf_take(struct pf_pair *pair, long src, long dst, long gwy)
{
    int a = shard(src), b = shard(dst), c = shard(gwy);
    if (a > b) { int t = a; a = b; b = t; }
    if (b > c) { int t = b; b = c; c = t; }
    if (a > b) { int t = a; a = b; b = t; }
    pair->a = a; pair->b = b; pair->c = c;
    net_take(&pf_locks[a], NET_PF + a);
    if (b != a) net_take(&pf_locks[b], NET_PF + b);
    if (c != b) net_take(&pf_locks[c], NET_PF + c);
}

static void pf_release(struct pf_pair *p)
{
    if (p->c != p->b) net_drop(&pf_locks[p->c]);
    if (p->b != p->a) net_drop(&pf_locks[p->b]);
    net_drop(&pf_locks[p->a]);
}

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
    arch_cas(&s->used, 1, 0);
    net_add(&pf_nstates, -1);
    net_add(&pfs.removals, 1);
}

static void sweep_shard(int j, long now)
{
    for (int h = j; h < PF_HASH; h += NSHARD) {
        int i = pf_head[h];
        while (i) {
            struct pf_state_k *s = &pf_st[i-1];
            int next = s->next;
            if (s->expire <= now) pf_unlink(i-1);
            i = next;
        }
    }
}

static void pf_expire(long now)
{
    if (!pf_st) return;
    for (int j = 0; j < NSHARD; j++) {
        net_take(&pf_locks[j], NET_PF + j);
        sweep_shard(j, now);
        net_drop(&pf_locks[j]);
    }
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
    int j = shard(ext_a);
    for (int pass = 0; pass < 2 && free < 0; pass++) {
        if (pass) sweep_shard(j, now);
        for (int k = 0; k < PF_NSTATES; k++) {
            int i = (hints[j] + k) % PF_NSTATES;
            if (!arch_cas(&pf_st[i].used, 0, 1)) { free = i; hints[j] = i + 1; break; }
        }
    }
    if (free < 0) { net_add(&pfs.state_limit, 1); return 0; }
    struct pf_state_k *s = &pf_st[free];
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
    net_add(&pf_nstates, 1);
    net_add(&pfs.inserts, 1);
    return s;
}

/* a free source port (or echo identifier) on gwy toward ext */
static long pf_port(int proto, long gwy, long ext, long ext_p, long lo, long hi)
{
    if (lo <= 0 || hi < lo) { lo = PF_PORT_LO; hi = PF_PORT_HI; }
    long span = hi - lo + 1;
    long pf_next_port = pf_next[shard(ext)] ? pf_next[shard(ext)] - 1 : PF_PORT_LO;
    for (long n = 0; n < span && n < 4096; n++) {
        long p = lo + (pf_next_port + n) % span;
        int f;
        if (!pf_find(proto, gwy, p, ext, ext_p, -1, &f)) { pf_next[shard(ext)] = 1 + (pf_next_port + n + 1) % span; return p; }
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
    struct pf_pair pair;
    pf_take(&pair, qsrc, qdst, qsrc);
    struct pf_state_k *s = pf_find(proto, qsrc, qsp, qdst, qdp, dir == PF_IN ? PF_OUT : PF_IN, &form);
    struct pf_state_k copy;
    if (s) {
        s->expire = clock_ms() + pf_timeout(s);
        copy = *s;
    }
    pf_release(&pair);
    if (!s) return 0;
    s = &copy;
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
