/* pfctl - control the packet filter of inet4 (pfctl(8), pf.conf(5),
 * os/modules/inet4/pf.h).
 *
 *   pfctl [-nv] -f FILE        load FILE's rules (- for standard input); -n parses only
 *   pfctl -e | -d              enable, disable
 *   pfctl [-v] -s rules|nat|state|info|all
 *   pfctl -F rules|nat|states|all
 *
 * The flags combine as pf's do: pfctl -f /etc/pf.conf -e. FILE is read
 * whole and checked before anything is loaded; the kernel takes the new
 * rules as one set (SIOCPFBEGIN, SIOCPFADD each, SIOCPFCOMMIT), so a
 * mistake leaves the rules that run as they were. Lists in braces make a
 * rule for each of their members (each combination for several lists),
 * as pf does. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <net/pfvar.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define MAXTOK 512
#define MAXRULES 256
#define MAXMACRO 64

static int fd = -1, verbose, errors;
static const char *fname;
static int line;

static void die(const char *msg)
{
    fprintf(stderr, "pfctl: %s\n", msg);
    exit(1);
}

static int sock(void)
{
    if (fd < 0) fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) die("socket: is inet4 loaded?");
    return fd;
}

static void pfioctl(long req, void *arg, const char *what)
{
    if (ioctl(sock(), req, arg) < 0) {
        perror(what);
        exit(1);
    }
}

/* ---- the file: lines, macros, tokens ---- */

static char *macro_name[MAXMACRO], *macro_val[MAXMACRO];
static int nmacro;

static void syntax(const char *what, const char *near)
{
    fprintf(stderr, "pfctl: %s:%d: %s%s%s%s\n", fname, line, what, near ? " near '" : "", near ? near : "",
            near ? "'" : "");
    errors++;
}

static const char *macro(const char *name)
{
    for (int i = 0; i < nmacro; i++) if (!strcmp(macro_name[i], name)) return macro_val[i];
    return 0;
}

/* $name expanded, quotes kept for the tokenizer */
static char *expand(const char *s)
{
    static char out[4096];
    int n = 0;
    while (*s && n < (int)sizeof out - 1) {
        if (*s == '$') {
            char name[64];
            int k = 0;
            s++;
            while ((*s == '_' || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9')) &&
                   k < 63) name[k++] = *s++;
            name[k] = 0;
            const char *v = macro(name);
            if (!v) { syntax("no such macro", name); v = ""; }
            while (*v && n < (int)sizeof out - 1) out[n++] = *v++;
        } else out[n++] = *s++;
    }
    out[n] = 0;
    return out;
}

static char *tok[MAXTOK];
static int ntok;

/* words; { } ( ) , ! -> < > = are tokens of their own; "quoted" is one */
static void tokenize(char *s)
{
    static char buf[4096];
    int n = 0;
    ntok = 0;
    while (*s) {
        if (*s == ' ' || *s == '\t' || *s == ',') { s++; continue; }
        if (ntok >= MAXTOK - 1 || n >= (int)sizeof buf - 64) { syntax("line too long", 0); break; }
        tok[ntok++] = buf + n;
        if (*s == '"') {
            s++;
            while (*s && *s != '"') buf[n++] = *s++;
            if (*s) s++;
        } else if (s[0] == '-' && s[1] == '>') { buf[n++] = '-'; buf[n++] = '>'; s += 2; }
        else if ((s[0] == '>' || s[0] == '<' || s[0] == '!') && s[1] == '=') { buf[n++] = *s++; buf[n++] = *s++; }
        else if (strchr("{}()!<>=", *s)) buf[n++] = *s++;
        else
            while (*s && !strchr(" \t,{}()!<>=\"", *s) && !(s[0] == '-' && s[1] == '>')) buf[n++] = *s++;
        buf[n++] = 0;
    }
    tok[ntok] = 0;
}

/* ---- what a rule may hold: lists of values ---- */

struct addr { struct pf_ioc_addr a; };
struct portr { long lo, hi; };
#define MAXLIST 32
struct alist { int n; struct pf_ioc_addr v[MAXLIST]; };
struct plist { int n; struct portr v[MAXLIST]; };
struct ilist { int n; long v[MAXLIST]; };

static int at;                          /* the next token */
static char *peek(void) { return at < ntok ? tok[at] : 0; }
static char *next(void) { return at < ntok ? tok[at++] : 0; }
static int is(const char *w) { return at < ntok && !strcmp(tok[at], w); }
static int take(const char *w) { if (is(w)) { at++; return 1; } return 0; }

static long num(const char *s, long lo, long hi)
{
    char *e;
    long v = strtol(s, &e, 10);
    if (!*s || *e || v < lo || v > hi) return -1;
    return v;
}

static const struct { const char *name; int port; } services[] = {
    { "ftp", 21 }, { "ssh", 22 }, { "telnet", 23 }, { "smtp", 25 }, { "domain", 53 }, { "bootps", 67 },
    { "bootpc", 68 }, { "tftp", 69 }, { "http", 80 }, { "www", 80 }, { "pop3", 110 }, { "ntp", 123 },
    { "imap", 143 }, { "snmp", 161 }, { "https", 443 }, { "submission", 587 }, { "imaps", 993 },
    { "pop3s", 995 }, { 0, 0 },
};

static long port_of(const char *s)
{
    long v = num(s, 0, 65535);
    if (v >= 0) return v;
    for (int i = 0; services[i].name; i++) if (!strcmp(services[i].name, s)) return services[i].port;
    return -1;
}

static int proto_of(const char *s)
{
    if (!strcmp(s, "tcp")) return IPPROTO_TCP;
    if (!strcmp(s, "udp")) return IPPROTO_UDP;
    if (!strcmp(s, "icmp")) return IPPROTO_ICMP;
    long v = num(s, 0, 255);
    return (int)v;
}

static int ifname_ok(const char *s)
{
    if (!*s || strlen(s) >= 16) return 0;
    for (const char *p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return 0;
    return 1;
}

static int one_addr(struct pf_ioc_addr *a)
{
    char *t = next(), *colon;
    memset(a, 0, sizeof *a);
    if (!t) return 0;
    if (!strcmp(t, "!")) { a->neg = 1; t = next(); if (!t) return 0; }
    if (!strcmp(t, "any")) { a->type = PF_ADDR_ANY; return 1; }
    if (!strcmp(t, "(")) {
        t = next();
        if (!t || !ifname_ok(t) || !take(")")) return 0;
        a->type = PF_ADDR_IF;
        strcpy(a->ifname, t);
        return 1;
    }
    if ((colon = strchr(t, ':'))) {
        *colon = 0;
        if (strcmp(colon + 1, "network") || !ifname_ok(t)) return 0;
        a->type = PF_ADDR_IFNET;
        strcpy(a->ifname, t);
        return 1;
    }
    char b[32];
    const char *slash = strchr(t, '/');
    long len = 32;
    struct in_addr ia;
    if (slash) {
        if (slash - t >= (long)sizeof b || (len = num(slash + 1, 0, 32)) < 0) return 0;
        memcpy(b, t, slash - t);
        b[slash - t] = 0;
    } else {
        if (strlen(t) >= sizeof b) return 0;
        strcpy(b, t);
    }
    if (inet_aton(b, &ia)) {
        a->type = PF_ADDR_MASK;
        a->addr = (long)ntohl(ia.s_addr);   /* pf's ioctl structures are host order */
        a->mask = len ? 4294967296L - (1L << (32 - len)) : 0;
        return 1;
    }
    if (!slash && ifname_ok(t)) {               /* a bare interface: its address */
        a->type = PF_ADDR_IF;
        strcpy(a->ifname, t);
        return 1;
    }
    return 0;
}

static int addr_list(struct alist *l)
{
    l->n = 0;
    if (take("{")) {
        while (!is("}")) {
            if (l->n == MAXLIST || !peek() || !one_addr(&l->v[l->n++])) return 0;
        }
        at++;
        return l->n > 0;
    }
    l->n = 1;
    return one_addr(&l->v[0]);
}

static int one_port(struct portr *p)
{
    char *t = next();
    if (!t) return 0;
    long lo = 0, hi = 65535;
    if (!strcmp(t, "=")) t = next();
    else if (!strcmp(t, ">") || !strcmp(t, ">=") || !strcmp(t, "<") || !strcmp(t, "<=")) {
        char *v = next();
        long x = v ? port_of(v) : -1;
        if (x < 0) return 0;
        if (t[0] == '>') lo = t[1] ? x : x + 1;
        else hi = t[1] ? x : x - 1;
        p->lo = lo;
        p->hi = hi;
        return lo <= hi;
    }
    if (!t) return 0;
    char *colon = strchr(t, ':');
    if (colon) {
        *colon = 0;
        lo = port_of(t);
        hi = port_of(colon + 1);
        if (lo < 0 || hi < lo) return 0;
    } else if ((lo = hi = port_of(t)) < 0) return 0;
    p->lo = lo;
    p->hi = hi;
    return 1;
}

static int port_list(struct plist *l)
{
    l->n = 0;
    if (take("{")) {
        while (!is("}")) {
            if (l->n == MAXLIST || !peek() || !one_port(&l->v[l->n++])) return 0;
        }
        at++;
        return l->n > 0;
    }
    l->n = 1;
    return one_port(&l->v[0]);
}

/* ---- the rules made so far, then loaded at once ---- */

static struct pf_ioc_rule rules[MAXRULES];
static int nrules;
static struct pf_ioc_opt opt;
static int nskip;

static void add_rule(struct pf_ioc_rule *r)
{
    if (nrules == MAXRULES) { syntax("too many rules (256)", 0); return; }
    rules[nrules++] = *r;
}

static long tcpflags(const char *s, int *ok)
{
    long v = 0;
    for (; *s; s++) {
        const char *k = strchr("FSRPAUEW", *s);
        if (!k) { *ok = 0; return 0; }
        v += 1L << (k - "FSRPAUEW");
    }
    return v;
}

/* "from SRC [port P] to DST [port P]" or "all" */
static int fromto(struct alist *src, struct plist *sp, struct alist *dst, struct plist *dp)
{
    src->n = dst->n = 1;
    memset(&src->v[0], 0, sizeof src->v[0]);
    memset(&dst->v[0], 0, sizeof dst->v[0]);
    sp->n = dp->n = 0;
    if (take("all")) return 1;
    if (take("from")) {
        if (!addr_list(src)) return 0;
        if (take("port") && !port_list(sp)) return 0;
    }
    if (take("to")) {
        if (!addr_list(dst)) return 0;
        if (take("port") && !port_list(dp)) return 0;
    }
    return 1;
}

/* each combination of the lists as a rule */
static void expand_rule(struct pf_ioc_rule *base, struct ilist *protos, struct alist *src, struct plist *sp,
                        struct alist *dst, struct plist *dp)
{
    for (int a = 0; a < (protos->n ? protos->n : 1); a++)
        for (int b = 0; b < src->n; b++)
            for (int c = 0; c < (sp->n ? sp->n : 1); c++)
                for (int d = 0; d < dst->n; d++)
                    for (int e = 0; e < (dp->n ? dp->n : 1); e++) {
                        struct pf_ioc_rule r = *base;
                        r.proto = protos->n ? protos->v[a] : base->proto;
                        r.src = src->v[b];
                        r.dst = dst->v[d];
                        r.sport_lo = sp->n ? sp->v[c].lo : 1;
                        r.sport_hi = sp->n ? sp->v[c].hi : 0;
                        r.dport_lo = dp->n ? dp->v[e].lo : 1;
                        r.dport_hi = dp->n ? dp->v[e].hi : 0;
                        if ((sp->n || dp->n) && r.proto != IPPROTO_TCP && r.proto != IPPROTO_UDP) {
                            syntax("ports need proto tcp or udp", 0);
                            return;
                        }
                        add_rule(&r);
                    }
}

static int iface(struct pf_ioc_rule *r)
{
    if (!take("on")) return 1;
    if (take("!")) r->ifneg = 1;
    char *t = next();
    if (!t || !ifname_ok(t)) return 0;
    strcpy(r->ifname, t);
    if (!if_nametoindex(t) && !errors) fprintf(stderr, "pfctl: %s:%d: warning: no interface %s now\n", fname, line, t);
    return 1;
}

static int protos(struct ilist *l)
{
    l->n = 0;
    if (!take("proto")) return 1;
    if (take("{")) {
        while (!is("}")) {
            char *t = next();
            int p = t ? proto_of(t) : -1;
            if (p < 0 || l->n == MAXLIST) return 0;
            l->v[l->n++] = p;
        }
        at++;
        return l->n > 0;
    }
    char *t = next();
    int p = t ? proto_of(t) : -1;
    if (p < 0) return 0;
    l->v[l->n++] = p;
    return 1;
}

static void filter_rule(int action)
{
    struct pf_ioc_rule r;
    struct ilist pl;
    struct alist src, dst;
    struct plist sp, dp;
    memset(&r, 0, sizeof r);
    r.list = PF_LIST_FILTER;
    r.action = action;
    r.keep = action == PF_PASS;         /* pass keeps state unless told otherwise */
    r.icmp_type = -1;
    if (action == PF_BLOCK) {               /* without return or drop: the block-policy so far */
        if (take("return")) r.ret = 1;
        else if (!take("drop")) r.ret = opt.block_return != 0;
    }
    if (take("in")) r.dir = PF_IN;
    else if (take("out")) r.dir = PF_OUT;
    if (take("log")) r.log = 1;
    if (take("quick")) r.quick = 1;
    if (!iface(&r)) { syntax("bad interface", peek()); return; }
    take("inet");
    if (!protos(&pl)) { syntax("bad protocol", peek()); return; }
    if (!fromto(&src, &sp, &dst, &dp)) { syntax("bad address or port", peek()); return; }
    while (peek()) {
        if (take("icmp-type")) {
            char *t = next();
            long v = t ? (!strcmp(t, "echoreq") ? 8 : !strcmp(t, "echorep") ? 0 : !strcmp(t, "unreach") ? 3 :
                          !strcmp(t, "timex") ? 11 : num(t, 0, 255)) : -1;
            if (v < 0) { syntax("bad icmp-type", t); return; }
            r.icmp_type = v;
            if (!pl.n) { pl.n = 1; pl.v[0] = IPPROTO_ICMP; }
        } else if (take("flags")) {
            char *t = next();
            if (!t) { syntax("flags what", 0); return; }
            if (strcmp(t, "any")) {
                char *slash = strchr(t, '/');
                int ok = 1;
                if (!slash) { syntax("flags need F/M, as S/SA", t); return; }
                *slash = 0;
                r.flags = tcpflags(t, &ok);
                r.flagmask = tcpflags(slash + 1, &ok);
                if (!ok || !r.flagmask || (r.flags & r.flagmask) != r.flags) { syntax("bad flags", t); return; }
            }
        } else if (take("keep") || take("modulate")) {
            if (!take("state")) { syntax("keep what", peek()); return; }
            r.keep = 1;
        } else if (take("no")) {
            if (!take("state")) { syntax("no what", peek()); return; }
            r.keep = 0;
        } else { syntax("syntax error", peek()); return; }
    }
    if (r.keep && action == PF_BLOCK) { syntax("block keeps no state", 0); return; }
    expand_rule(&r, &pl, &src, &sp, &dst, &dp);
}

/* nat on IF ... -> ADDR [port LO[:HI]]; rdr on IF ... -> ADDR [port P[:Q]] */
static void translation_rule(int action)
{
    struct pf_ioc_rule r;
    struct ilist pl;
    struct alist src, dst;
    struct plist sp, dp;
    memset(&r, 0, sizeof r);
    r.list = action == PF_NAT ? PF_LIST_NAT : PF_LIST_RDR;
    r.action = action;
    r.icmp_type = -1;
    take("pass");
    if (!is("on")) { syntax(action == PF_NAT ? "nat needs on IF" : "rdr needs on IF", peek()); return; }
    if (!iface(&r) || r.ifneg) { syntax("bad interface", peek()); return; }
    take("inet");
    if (!protos(&pl)) { syntax("bad protocol", peek()); return; }
    if (!fromto(&src, &sp, &dst, &dp)) { syntax("bad address or port", peek()); return; }
    if (!take("->")) { syntax("expected ->", peek()); return; }
    if (!one_addr(&r.to) || r.to.type == PF_ADDR_ANY || r.to.type == PF_ADDR_IFNET || r.to.neg ||
        (r.to.type == PF_ADDR_MASK && r.to.mask != 4294967295L)) {
        syntax("the address after -> is one address or (IF)", peek());
        return;
    }
    if (take("port")) {
        struct portr p;
        if (!one_port(&p)) { syntax("bad port", peek()); return; }
        r.to_port_lo = p.lo;
        r.to_port_hi = p.hi;
    }
    if (peek()) { syntax("syntax error", peek()); return; }
    expand_rule(&r, &pl, &src, &sp, &dst, &dp);
}

static void set_option(void)
{
    if (take("skip")) {
        if (!take("on")) { syntax("set skip on IF", peek()); return; }
        int list = take("{");
        while (peek() && !is("}")) {
            char *t = next();
            if (!ifname_ok(t)) { syntax("bad interface", t); return; }
            if (nskip < 4) strcpy(opt.skip[nskip++], t);
            else { syntax("at most four interfaces skipped", t); return; }
            if (!list) break;
        }
        if (list && !take("}")) { syntax("expected }", peek()); return; }
    } else if (take("block-policy")) {
        if (take("return")) opt.block_return = 1;
        else if (take("drop")) opt.block_return = 0;
        else { syntax("block-policy drop or return", peek()); return; }
    } else { syntax("unknown option", peek()); return; }
    if (peek()) syntax("syntax error", peek());
}

static void statement(char *s)
{
    /* name = value: a macro */
    char *eq = strchr(s, '=');
    if (eq && s[0] != '$') {
        char name[64];
        int k = 0;
        char *p = s;
        while (*p == ' ' || *p == '\t') p++;
        while ((*p == '_' || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')) && k < 63)
            name[k++] = *p++;
        name[k] = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (k && p == eq && strncmp(s, "pass", 4) && strncmp(s, "block", 5)) {
            char *v = expand(eq + 1);
            while (*v == ' ' || *v == '\t') v++;
            int n = (int)strlen(v);
            while (n && (v[n - 1] == ' ' || v[n - 1] == '\t')) v[--n] = 0;
            if (n >= 2 && v[0] == '"' && v[n - 1] == '"') { v[n - 1] = 0; v++; }
            if (nmacro == MAXMACRO) { syntax("too many macros", name); return; }
            macro_name[nmacro] = strdup(name);
            macro_val[nmacro++] = strdup(v);
            return;
        }
    }
    tokenize(expand(s));
    at = 0;
    if (!ntok) return;
    char *w = next();
    if (!strcmp(w, "pass")) filter_rule(PF_PASS);
    else if (!strcmp(w, "block")) filter_rule(PF_BLOCK);
    else if (!strcmp(w, "nat")) translation_rule(PF_NAT);
    else if (!strcmp(w, "rdr")) translation_rule(PF_RDR);
    else if (!strcmp(w, "set")) set_option();
    else syntax("unknown statement", w);
}

static void parse_file(const char *path)
{
    FILE *f = strcmp(path, "-") ? fopen(path, "r") : stdin;
    char buf[1024], stmt[4096];
    int len = 0, first = 0;
    fname = path;
    if (!f) { perror(path); exit(1); }
    line = 0;
    while (fgets(buf, sizeof buf, f)) {
        line++;
        char *hash = strchr(buf, '#');
        if (hash) *hash = 0;
        int n = (int)strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t')) buf[--n] = 0;
        int more = n && buf[n - 1] == '\\';
        if (more) buf[--n] = 0;
        if (!len) first = line;
        if (len + n + 2 >= (int)sizeof stmt) { syntax("statement too long", 0); len = 0; continue; }
        memcpy(stmt + len, buf, n);
        len += n;
        stmt[len++] = ' ';
        stmt[len] = 0;
        if (more) continue;
        int save = line;
        line = first;
        statement(stmt);
        line = save;
        len = 0;
    }
    if (f != stdin) fclose(f);
}

static void load(void)
{
    pfioctl(SIOCPFBEGIN, 0, "pfctl: begin");
    for (int i = 0; i < nrules; i++)
        if (ioctl(sock(), SIOCPFADD, &rules[i]) < 0) {
            perror("pfctl: a rule the kernel refuses");
            exit(1);
        }
    pfioctl(SIOCPFSETOPT, &opt, "pfctl: options");
    pfioctl(SIOCPFCOMMIT, 0, "pfctl: commit");
}

/* ---- showing ---- */

static char *ip(long v)
{
    static char b[4][16];
    static int k;
    struct in_addr a;
    a.s_addr = htonl((in_addr_t)v);
    k = (k + 1) % 4;
    inet_ntop(AF_INET, &a, b[k], 16);
    return b[k];
}

static int prefix_len(long mask)
{
    int n = 0;
    for (long b = 2147483648L; b && (mask / b) % 2; b /= 2) n++;
    return n;
}

static void put_addr(struct pf_ioc_addr *a)
{
    if (a->neg) printf("! ");
    if (a->type == PF_ADDR_ANY) printf("any");
    else if (a->type == PF_ADDR_IF) printf("(%s)", a->ifname[0] ? a->ifname : "?");
    else if (a->type == PF_ADDR_IFNET) printf("%s:network", a->ifname[0] ? a->ifname : "?");
    else if (a->mask == 4294967295L) printf("%s", ip(a->addr));
    else printf("%s/%d", ip(a->addr), prefix_len(a->mask));
}

static void put_port(long lo, long hi)
{
    if (lo > hi) return;
    if (lo == hi) printf(" port %ld", lo);
    else printf(" port %ld:%ld", lo, hi);
}

static const char *proto_name(long p)
{
    static char b[8];
    if (p == IPPROTO_TCP) return "tcp";
    if (p == IPPROTO_UDP) return "udp";
    if (p == IPPROTO_ICMP) return "icmp";
    snprintf(b, sizeof b, "%ld", p);
    return b;
}

static void put_flags(long v)
{
    for (int i = 0; i < 8; i++) if ((v >> i) & 1) putchar("FSRPAUEW"[i]);
}

static void put_rule(struct pf_ioc_rule *r)
{
    if (r->action == PF_PASS) printf("pass");
    else if (r->action == PF_BLOCK) printf(r->ret ? "block return" : "block drop");
    else printf(r->action == PF_NAT ? "nat" : "rdr");
    if (r->list == PF_LIST_FILTER && r->dir) printf(r->dir == PF_IN ? " in" : " out");
    if (r->log) printf(" log");
    if (r->quick) printf(" quick");
    if (r->ifname[0]) printf(" on %s%s", r->ifneg ? "! " : "", r->ifname);
    if (r->proto) printf(" proto %s", proto_name(r->proto));
    if (r->src.type == PF_ADDR_ANY && !r->src.neg && r->dst.type == PF_ADDR_ANY && !r->dst.neg &&
        r->sport_lo > r->sport_hi && r->dport_lo > r->dport_hi) printf(" all");
    else {
        printf(" from ");
        put_addr(&r->src);
        put_port(r->sport_lo, r->sport_hi);
        printf(" to ");
        put_addr(&r->dst);
        put_port(r->dport_lo, r->dport_hi);
    }
    if (r->icmp_type >= 0) printf(" icmp-type %ld", r->icmp_type);
    if (r->flagmask) { printf(" flags "); put_flags(r->flags); putchar('/'); put_flags(r->flagmask); }
    if (r->list != PF_LIST_FILTER) {
        printf(" -> ");
        put_addr(&r->to);
        if (r->to_port_lo) {
            if (r->to_port_hi > r->to_port_lo) printf(" port %ld:%ld", r->to_port_lo, r->to_port_hi);
            else printf(" port %ld", r->to_port_lo);
        }
    } else if (r->action == PF_PASS && !r->keep) printf(" no state");
    else if (r->action == PF_PASS) printf(" keep state");
    printf("\n");
    if (verbose)
        printf("  [ Evaluations: %-8ld Packets: %-8ld Bytes: %-10ld States: %-6ld ]\n", r->evaluations, r->packets,
               r->bytes, r->states);
}

static void show_rules(int list)
{
    struct pf_ioc_rule r;
    for (long i = 0;; i++) {
        memset(&r, 0, sizeof r);
        r.nr = i;
        r.list = list;
        if (ioctl(sock(), SIOCPFGETRULE, &r) < 0) return;
        put_rule(&r);
    }
}

static const char *tcp_state(long s)
{
    static const char *names[] = { "NONE", "SYN_SENT", "ESTABLISHED", "FIN_WAIT", "CLOSED" };
    return s >= 0 && s <= 4 ? names[s] : "?";
}

static void show_states(void)
{
    struct pf_ioc_state s;
    for (long next = 0;; next = s.nr) {
        memset(&s, 0, sizeof s);
        s.nr = next;
        if (ioctl(sock(), SIOCPFGETSTATE, &s) < 0) return;
        printf("%-5s %-4s ", s.ifname[0] ? s.ifname : "all", proto_name(s.proto));
        if (s.nat == 1)
            printf("%s:%ld (%s:%ld) -> %s:%ld", ip(s.gwy_addr), s.gwy_port, ip(s.lan_addr), s.lan_port, ip(s.ext_addr),
                   s.ext_port);
        else if (s.nat == 2)
            printf("%s:%ld (%s:%ld) <- %s:%ld", ip(s.lan_addr), s.lan_port, ip(s.gwy_addr), s.gwy_port, ip(s.ext_addr),
                   s.ext_port);
        else
            printf("%s:%ld %s %s:%ld", ip(s.lan_addr), s.lan_port, s.dir == PF_IN ? "<-" : "->", ip(s.ext_addr),
                   s.ext_port);
        if (s.proto == IPPROTO_TCP) printf("    %s:%s", tcp_state(s.src_state), tcp_state(s.dst_state));
        else if (s.proto == IPPROTO_UDP) printf("    %s", s.dst_state ? "MULTIPLE" : "SINGLE");
        printf("\n");
        if (verbose)
            printf("   age %lds, expires in %lds, %ld packets, %ld bytes\n", s.age, s.expire, s.packets, s.bytes);
    }
}

static void show_info(void)
{
    struct pf_ioc_status st;
    memset(&st, 0, sizeof st);
    pfioctl(SIOCPFSTATUS, &st, "pfctl: status");
    if (st.enabled) printf("Status: Enabled for %ld s\n\n", st.since);
    else printf("Status: Disabled\n\n");
    printf("Rules: %ld filter, %ld nat, %ld rdr\n\n", st.rules, st.nat_rules, st.rdr_rules);
    printf("State Table                          Total\n");
    printf("  current entries              %10ld\n", st.states);
    printf("  limit                        %10ld\n", st.max_states);
    printf("  searches                     %10ld\n", st.searches);
    printf("  inserts                      %10ld\n", st.inserts);
    printf("  removals                     %10ld\n", st.removals);
    printf("Counters\n");
    printf("  passed                       %10ld\n", st.passed);
    printf("  blocked                      %10ld\n", st.blocked);
    printf("  match                        %10ld\n", st.matched);
    printf("  short                        %10ld\n", st.short_packets);
    printf("  state-limit                  %10ld\n", st.state_limit);
    printf("  translate                    %10ld\n", st.translate_fail);
    if (verbose)
        printf("Interfaces\n  in   %ld packets, %ld bytes\n  out  %ld packets, %ld bytes\n", st.packets_in, st.bytes_in,
               st.packets_out, st.bytes_out);
}

/* the active rules of the lists kept, loaded again without the others */
static void flush(int filter, int nat)
{
    struct pf_ioc_rule r;
    nrules = 0;
    for (int list = PF_LIST_FILTER; list <= PF_LIST_RDR; list++) {
        if ((list == PF_LIST_FILTER && filter) || (list != PF_LIST_FILTER && nat)) continue;
        for (long i = 0;; i++) {
            memset(&r, 0, sizeof r);
            r.nr = i;
            r.list = list;
            if (ioctl(sock(), SIOCPFGETRULE, &r) < 0) break;
            if (nrules < MAXRULES) rules[nrules++] = r;
        }
    }
    load();
}

static int usage(void)
{
    fprintf(stderr, "usage: pfctl [-dehnv] [-f file] [-s rules|nat|state|info|all] [-F rules|nat|states|all]\n");
    return 2;
}

int main(int argc, char **argv)
{
    char *file = 0, *show = 0, *fl = 0;
    int enable = 0, disable = 0, noload = 0, c;
    while ((c = getopt(argc, argv, "def:hns:vF:")) != -1) {
        switch (c) {
        case 'd': disable = 1; break;
        case 'e': enable = 1; break;
        case 'f': file = optarg; break;
        case 'n': noload = 1; break;
        case 's': show = optarg; break;
        case 'v': verbose = 1; break;
        case 'F': fl = optarg; break;
        default: return usage();
        }
    }
    if (optind != argc || (!file && !show && !fl && !enable && !disable)) return usage();
    if (file) {
        parse_file(file);
        if (errors) { fprintf(stderr, "pfctl: %s: %d error%s, nothing loaded\n", file, errors, errors > 1 ? "s" : ""); return 1; }
        if (!noload) load();
        else if (verbose)
            for (int i = 0; i < nrules; i++) put_rule(&rules[i]);
    }
    if (fl) {
        if (!strcmp(fl, "rules")) flush(1, 0);
        else if (!strcmp(fl, "nat")) flush(0, 1);
        else if (!strcmp(fl, "states") || !strcmp(fl, "state")) pfioctl(SIOCPFCLRSTATES, 0, "pfctl: flush states");
        else if (!strcmp(fl, "all")) { flush(1, 1); pfioctl(SIOCPFCLRSTATES, 0, "pfctl: flush states"); }
        else return usage();
    }
    if (disable) { pfioctl(SIOCPFSTOP, 0, "pfctl: disable"); printf("pf disabled\n"); }
    if (enable) { pfioctl(SIOCPFSTART, 0, "pfctl: enable"); printf("pf enabled\n"); }
    if (show) {
        if (!strcmp(show, "rules")) show_rules(PF_LIST_FILTER);
        else if (!strcmp(show, "nat")) { show_rules(PF_LIST_NAT); show_rules(PF_LIST_RDR); }
        else if (!strcmp(show, "state") || !strcmp(show, "states")) show_states();
        else if (!strcmp(show, "info")) show_info();
        else if (!strcmp(show, "all")) {
            printf("TRANSLATION RULES:\n"); show_rules(PF_LIST_NAT); show_rules(PF_LIST_RDR);
            printf("\nFILTER RULES:\n"); show_rules(PF_LIST_FILTER);
            printf("\nSTATES:\n"); show_states();
            printf("\nINFO:\n"); show_info();
        } else return usage();
    }
    return 0;
}
