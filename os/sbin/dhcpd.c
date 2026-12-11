/* dhcpd [-dn] [-c FILE] [-l FILE] [-r] IF... - a DHCP server (RFC 2131,
 * 2132) for the subnets of /etc/dhcpd.conf (dhcpd.conf(5)) on the
 * interfaces named: a router's LAN side, or any network of its own.
 *
 * Each interface gets a socket of its own (SIOCDHCPD: port 67 there,
 * replies to port 68 from the interface's address), so the same box can
 * serve several networks and still use DHCP as a client on another.
 * DISCOVER is answered with an OFFER of the client's fixed address, its
 * previous one, the one it asks for or the first free one of the range;
 * REQUEST (selecting, init-reboot, renewing, rebinding) with ACK or NAK;
 * RELEASE frees the lease, DECLINE sets the address aside for a lease
 * time, INFORM gets the options alone. Replies go out as broadcasts,
 * or to the client's address when it has one. Leases are kept in
 * /var/db/dhcpd.leases, written whole on every change, so they last over
 * a restart. The options given: the netmask, routers (default: the
 * interface's address), domain-name-servers (default: those of
 * /etc/resolv.conf; -r: the interface's address, for a router running
 * dnsfwd(8)), domain-name, the lease time and renewal times.
 *
 * Leases granted, refused, released and declined are logged at notice
 * (what syslogd keeps by default), offers and INFORM at info; without a
 * syslogd the records go to the console. -d logs to stderr too; -n checks the
 * configuration and exits. Wire octets occupy one char on either
 * machine, as in dhclient. */
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define BCAST 4294967295L
#define MAXIF 4
#define MAXNET 8
#define MAXHOST 32
#define MAXLEASE 512
#define MAXDNS 3
#define OFFER_HOLD 60                  /* an offered address waits this long for its REQUEST */

enum { DISCOVER = 1, OFFER, REQUEST, DECLINE, ACK, NAK, RELEASE, INFORM };

struct host { char name[32]; unsigned char mac[6]; long addr; };
struct net {
    long addr, mask, first, last, routers, dns[MAXDNS];
    int ndns, have_routers, have_dns;
    long lease_time;
    char domain[64];
    struct host hosts[MAXHOST];
    int nhosts;
};
struct lease {
    long addr, ends;                   /* ends: seconds since the epoch; 0 = free */
    unsigned char mac[6];
    int offered, declined;
    char name[32];
};
struct iface { char name[IFNAMSIZ]; long addr, mask; int fd; struct net *net; };

static struct net nets[MAXNET];
static int nnets;
static struct lease leases[MAXLEASE];
static struct iface ifs[MAXIF];
static int nifs;
static char *conffile = "/etc/dhcpd.conf", *leasefile = "/var/db/dhcpd.leases";
static int foreground, router_dns;
static long resolv_dns[MAXDNS];
static int nresolv;
static const unsigned char cookie[4] = { 99, 130, 83, 99 };
static volatile sig_atomic_t stopping;

static void say(int level, const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    syslog(level, "%s", b);
    if (foreground) fprintf(stderr, "dhcpd: %s\n", b);
}

static char *ip(long a)
{
    static char buf[4][16];
    static int k;
    struct in_addr x;
    x.s_addr = htonl((in_addr_t)a);           /* dhcpd's numbers are host order */
    k = (k + 1) % 4;
    snprintf(buf[k], sizeof buf[k], "%s", inet_ntoa(x));
    return buf[k];
}

static char *macstr(const unsigned char *m)
{
    static char buf[2][18];
    static int k;
    k = (k + 1) % 2;
    snprintf(buf[k], sizeof buf[k], "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    return buf[k];
}

static long now(void) { return (long)time(0); }

/* A clock set late (ntpdate after a boot without a network, say) moves
 * the wall time by years in one step: the leases move with it, so a
 * lease granted under the old time neither looks expired nor lasts for
 * ever. Steps over a minute count; the uptime tells them from time. */
static long clock_wall, clock_up;
static int nleases;
static struct lease *lease_table(void);
static void save_leases(void);
static void follow_clock(void)
{
    long w = now(), u = uptime() / 1000;
    if (clock_up) {
        long step = w - (clock_wall + (u - clock_up));
        if (step > 60 || step < -60) {
            struct lease *l = lease_table();
            for (int i = 0; i < nleases; i++) if (l[i].ends) l[i].ends += step;
            say(LOG_NOTICE, "the clock moved by %ld s: the leases moved with it", step);
            save_leases();
        }
    }
    clock_wall = w;
    clock_up = u;
}
static long netpart(long a, long m) { return a - a % (BCAST + 1 - m); }

/* ---------------- the configuration ---------------- */

static char *src;                      /* the file, being read */
static int line = 1;
static char tok[128];

static int next(void)                  /* the next token into tok; 0 at the end */
{
    for (;;) {
        while (*src && isspace((unsigned char)*src)) { if (*src == '\n') line++; src++; }
        if (*src == '#') { while (*src && *src != '\n') src++; continue; }
        break;
    }
    if (!*src) return 0;
    int n = 0;
    if (strchr("{};,", *src)) { tok[0] = *src++; tok[1] = 0; return 1; }
    if (*src == '"') {
        src++;
        while (*src && *src != '"' && *src != '\n' && n < (int)sizeof tok - 1) tok[n++] = *src++;
        if (*src != '"') return -1;
        src++;
        tok[n] = 0;
        return 2;
    }
    while (*src && !isspace((unsigned char)*src) && !strchr("{};,#\"", *src) && n < (int)sizeof tok - 1) tok[n++] = *src++;
    tok[n] = 0;
    return 1;
}

static int bad(const char *what)
{
    fprintf(stderr, "dhcpd: %s, line %d: %s%s%s\n", conffile, line, what, *tok ? " at " : "", tok);
    return -1;
}

static int want(const char *t) { return next() > 0 && !strcmp(tok, t) ? 0 : -1; }

static int address(long *a)
{
    struct in_addr x;
    if (next() <= 0 || !inet_aton(tok, &x)) return -1;
    *a = (long)ntohl(x.s_addr);
    return 0;
}

static int number(long *v)
{
    char *end;
    if (next() <= 0 || !isdigit((unsigned char)tok[0])) return -1;
    *v = (long)strtoul(tok, &end, 10);
    return *end ? -1 : 0;
}

static int parse_mac(const char *s, unsigned char *m)
{
    for (int i = 0; i < 6; i++) {
        char *end;
        unsigned long v = strtoul((char *)s, &end, 16);
        if (end == s || end - s > 2 || v > 255 || (i < 5 ? *end != ':' : *end != 0)) return -1;
        m[i] = (unsigned char)v;
        s = end + 1;
    }
    return 0;
}

static int addresses(long *out, int max, int *n)   /* a, b, c; */
{
    *n = 0;
    for (;;) {
        long a;
        if (address(&a) < 0) return -1;
        if (*n < max) out[(*n)++] = a;
        if (next() <= 0) return -1;
        if (!strcmp(tok, ";")) return 0;
        if (strcmp(tok, ",")) return -1;
    }
}

static int parse_host(struct net *n)
{
    if (n->nhosts == MAXHOST) return bad("too many hosts");
    struct host *h = &n->hosts[n->nhosts];
    memset(h, 0, sizeof *h);
    if (next() <= 0) return bad("a host needs a name");
    snprintf(h->name, sizeof h->name, "%s", tok);
    if (want("{") < 0) return bad("expected {");
    int have_mac = 0;
    for (;;) {
        if (next() <= 0) return bad("unfinished host");
        if (!strcmp(tok, "}")) break;
        if (!strcmp(tok, "hardware")) {
            if (want("ethernet") < 0 || next() <= 0 || parse_mac(tok, h->mac) < 0 || want(";") < 0)
                return bad("expected hardware ethernet xx:xx:xx:xx:xx:xx;");
            have_mac = 1;
        } else if (!strcmp(tok, "fixed-address")) {
            if (address(&h->addr) < 0 || want(";") < 0) return bad("expected fixed-address A.B.C.D;");
        } else return bad("unknown host statement");
    }
    if (!have_mac || !h->addr) return bad("a host needs hardware ethernet and fixed-address");
    if (netpart(h->addr, n->mask) != n->addr) return bad("fixed-address outside its subnet");
    n->nhosts++;
    return 0;
}

static int parse_conf(void)
{
    FILE *f = fopen(conffile, "r");
    if (!f) { fprintf(stderr, "dhcpd: %s: %s\n", conffile, strerror(errno)); return -1; }
    static char text[16384];
    long n = (long)fread(text, 1, sizeof text - 1, f);
    fclose(f);
    if (n == (long)sizeof text - 1) { fprintf(stderr, "dhcpd: %s: too long\n", conffile); return -1; }
    text[n] = 0;
    src = text;
    for (;;) {
        int t = next();
        if (t == 0) break;
        if (t < 0 || strcmp(tok, "subnet")) return bad("expected subnet");
        if (nnets == MAXNET) return bad("too many subnets");
        struct net *s = &nets[nnets];
        memset(s, 0, sizeof *s);
        s->lease_time = 3600;
        if (address(&s->addr) < 0 || want("netmask") < 0 || address(&s->mask) < 0 || want("{") < 0)
            return bad("expected subnet A.B.C.D netmask A.B.C.D {");
        long hostbits = BCAST - s->mask;
        while (hostbits % 2) hostbits /= 2;
        if (hostbits || s->mask < 2147483648L || netpart(s->addr, s->mask) != s->addr)
            return bad("not a subnet with its netmask");
        for (;;) {
            if (next() <= 0) return bad("unfinished subnet");
            if (!strcmp(tok, "}")) break;
            if (!strcmp(tok, "range")) {
                if (address(&s->first) < 0 || address(&s->last) < 0 || want(";") < 0)
                    return bad("expected range A.B.C.D A.B.C.D;");
                if (s->first > s->last || netpart(s->first, s->mask) != s->addr ||
                    netpart(s->last, s->mask) != s->addr || s->first == s->addr ||
                    s->last == s->addr + (BCAST - s->mask)) return bad("range not inside its subnet");
            } else if (!strcmp(tok, "option")) {
                if (next() <= 0) return bad("expected an option");
                if (!strcmp(tok, "routers")) {
                    int k;
                    if (addresses(&s->routers, 1, &k) < 0) return bad("expected option routers A.B.C.D;");
                    s->have_routers = 1;
                } else if (!strcmp(tok, "domain-name-servers")) {
                    if (addresses(s->dns, MAXDNS, &s->ndns) < 0) return bad("expected option domain-name-servers A.B.C.D, ...;");
                    s->have_dns = 1;
                } else if (!strcmp(tok, "domain-name")) {
                    if (next() != 2 || strlen(tok) >= sizeof s->domain) return bad("expected option domain-name \"NAME\";");
                    strcpy(s->domain, tok);
                    if (want(";") < 0) return bad("expected ;");
                } else return bad("unknown option");
            } else if (!strcmp(tok, "default-lease-time")) {
                if (number(&s->lease_time) < 0 || s->lease_time < 60 || s->lease_time > 31536000 || want(";") < 0)
                    return bad("expected default-lease-time SECONDS; (60 to a year)");
            } else if (!strcmp(tok, "host")) {
                if (parse_host(s) < 0) return -1;
            } else return bad("unknown subnet statement");
        }
        if (!s->first && !s->nhosts) return bad("a subnet needs a range or a host");
        nnets++;
    }
    if (!nnets) { fprintf(stderr, "dhcpd: %s: no subnet\n", conffile); return -1; }
    return 0;
}

/* the name servers of /etc/resolv.conf, for subnets that name none */
static void read_resolv(void)
{
    FILE *f = fopen("/etc/resolv.conf", "r");
    char l[128];
    if (!f) return;
    while (fgets(l, sizeof l, f) && nresolv < MAXDNS) {
        char a[64];
        struct in_addr x;
        if (sscanf(l, "nameserver %63s", a) == 1 && inet_aton(a, &x) && ntohl(x.s_addr) / 16777216 != 127)
            resolv_dns[nresolv++] = (long)ntohl(x.s_addr);
    }
    fclose(f);
}

/* ---------------- leases ---------------- */

static struct lease *lease_table(void) { return leases; }

static void save_leases(void)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.new", leasefile);
    FILE *f = fopen(tmp, "w");
    if (!f) { say(LOG_ERR, "%s: %s", tmp, strerror(errno)); return; }
    fprintf(f, "# dhcpd(8) leases: address, hardware address, end (seconds since 1970), name\n");
    for (int i = 0; i < nleases; i++) {
        struct lease *l = &leases[i];
        if (!l->ends || l->offered) continue;
        fprintf(f, "%s %s %ld %s\n", ip(l->addr), l->declined ? "declined" : macstr(l->mac), l->ends,
                l->name[0] ? l->name : "-");
    }
    if (fflush(f) || fsync(fileno(f)) < 0) say(LOG_ERR, "%s: %s", tmp, strerror(errno));
    fclose(f);
    if (rename(tmp, leasefile) < 0) say(LOG_ERR, "%s: %s", leasefile, strerror(errno));
}

static void load_leases(void)
{
    FILE *f = fopen(leasefile, "r");
    char l[160];
    if (!f) return;
    while (fgets(l, sizeof l, f) && nleases < MAXLEASE) {
        char a[32], m[32], name[32];
        long ends;
        struct in_addr x;
        if (l[0] == '#' || sscanf(l, "%31s %31s %ld %31s", a, m, &ends, name) != 4 || !inet_aton(a, &x)) continue;
        struct lease *e = &leases[nleases];
        memset(e, 0, sizeof *e);
        e->addr = (long)ntohl(x.s_addr);
        e->ends = ends;
        if (!strcmp(m, "declined")) e->declined = 1;
        else if (parse_mac(m, e->mac) < 0) continue;
        if (strcmp(name, "-")) snprintf(e->name, sizeof e->name, "%s", name);
        nleases++;
    }
    fclose(f);
}

static struct lease *lease_of_addr(long a)
{
    for (int i = 0; i < nleases; i++) if (leases[i].addr == a) return &leases[i];
    return 0;
}

static struct lease *lease_of_mac(struct net *n, const unsigned char *m)
{
    for (int i = 0; i < nleases; i++)
        if (!leases[i].declined && !memcmp(leases[i].mac, m, 6) && netpart(leases[i].addr, n->mask) == n->addr)
            return &leases[i];
    return 0;
}

static int lease_live(struct lease *l) { return l && l->ends > now(); }

static struct host *fixed_of_mac(struct net *n, const unsigned char *m)
{
    for (int i = 0; i < n->nhosts; i++) if (!memcmp(n->hosts[i].mac, m, 6)) return &n->hosts[i];
    return 0;
}

static int fixed_addr(struct net *n, long a)
{
    for (int i = 0; i < n->nhosts; i++) if (n->hosts[i].addr == a) return 1;
    return 0;
}

static int in_range(struct net *n, long a) { return n->first && a >= n->first && a <= n->last; }

/* may this client have address a on net n? */
static int free_for(struct net *n, struct iface *f, long a, const unsigned char *m)
{
    if (a == f->addr || fixed_addr(n, a)) return 0;
    if (!in_range(n, a)) return 0;
    struct lease *l = lease_of_addr(a);
    return !lease_live(l) || (!l->declined && !memcmp(l->mac, m, 6));
}

/* the address to offer: fixed, previous, asked for, or the first free
 * one (never leased before taken first, then the longest expired) */
static long choose(struct net *n, struct iface *f, const unsigned char *m, long asked)
{
    struct host *h = fixed_of_mac(n, m);
    if (h) return h->addr;
    struct lease *l = lease_of_mac(n, m);
    if (l && free_for(n, f, l->addr, m)) return l->addr;
    if (asked && free_for(n, f, asked, m)) return asked;
    long best = 0, best_end = 0;
    for (long a = n->first; n->first && a <= n->last; a++) {
        if (!free_for(n, f, a, m)) continue;
        struct lease *o = lease_of_addr(a);
        if (!o) return a;
        if (!best || o->ends < best_end) { best = a; best_end = o->ends; }
    }
    return best;
}

static struct lease *record(long a, const unsigned char *m, long ends, int offered, const char *name)
{
    struct lease *l = lease_of_addr(a);
    if (!l) {
        if (nleases == MAXLEASE) {            /* take the longest expired */
            int k = -1;
            for (int i = 0; i < nleases; i++)
                if (!lease_live(&leases[i]) && (k < 0 || leases[i].ends < leases[k].ends)) k = i;
            if (k < 0) return 0;
            l = &leases[k];
        } else l = &leases[nleases++];
    }
    memset(l, 0, sizeof *l);
    l->addr = a;
    memcpy(l->mac, m, 6);
    l->ends = ends;
    l->offered = offered;
    if (name) snprintf(l->name, sizeof l->name, "%s", name);
    return l;
}

/* ---------------- messages ---------------- */

static long get32(const unsigned char *p) { return ((p[0] * 256L + p[1]) * 256 + p[2]) * 256 + p[3]; }
static void put32(unsigned char *p, long v) { for (int i = 3; i >= 0; i--) { p[i] = (unsigned char)(v % 256); v /= 256; } }

struct msg {
    int type;
    unsigned char xid[4], flags[2], mac[6];
    long ciaddr, giaddr, requested, server;
    char name[32];
};

static int read_options(const unsigned char *p, int n, struct msg *m, int *overload)
{
    for (int at = 0; at < n;) {
        int code = p[at++];
        if (code == 255) return 0;
        if (code == 0) continue;
        if (at == n) return -1;
        int len = p[at++];
        if (len > n - at) return -1;
        const unsigned char *v = p + at;
        at += len;
        if (code == 53 && len == 1) m->type = v[0];
        else if (code == 50 && len == 4) m->requested = get32(v);
        else if (code == 54 && len == 4) m->server = get32(v);
        else if (code == 52 && len == 1 && overload) *overload = v[0];
        else if (code == 12 && len > 0) {
            int k = 0;
            for (int i = 0; i < len && k < (int)sizeof m->name - 1; i++)
                if (isalnum(v[i]) || v[i] == '-' || v[i] == '_' || v[i] == '.') m->name[k++] = (char)v[i];
            m->name[k] = 0;
        }
    }
    return 0;
}

static int parse_msg(const unsigned char *b, int n, struct msg *m)
{
    memset(m, 0, sizeof *m);
    if (n < 240 || b[0] != 1 || b[1] != 1 || b[2] != 6 || memcmp(b + 236, cookie, 4)) return -1;
    memcpy(m->xid, b + 4, 4);
    memcpy(m->flags, b + 10, 2);
    m->ciaddr = get32(b + 12);
    m->giaddr = get32(b + 24);
    memcpy(m->mac, b + 28, 6);
    int overload = 0;
    if (read_options(b + 240, n - 240, m, &overload) < 0) return -1;
    if (overload & 1) read_options(b + 108, 128, m, 0);
    if (overload & 2) read_options(b + 44, 64, m, 0);
    return m->type >= DISCOVER && m->type <= INFORM ? 0 : -1;
}

static unsigned char *opt32(unsigned char *p, int code, long v) { *p++ = (unsigned char)code; *p++ = 4; put32(p, v); return p + 4; }

static void send_reply(struct iface *f, struct msg *m, int type, long yiaddr, long lease_time)
{
    struct net *n = f->net;
    unsigned char b[576], *p = b + 240;
    memset(b, 0, sizeof b);
    b[0] = 2; b[1] = 1; b[2] = 6;
    memcpy(b + 4, m->xid, 4);
    memcpy(b + 10, m->flags, 2);
    if (type == ACK && m->type == INFORM) put32(b + 12, m->ciaddr);
    put32(b + 16, yiaddr);
    memcpy(b + 28, m->mac, 6);
    memcpy(b + 236, cookie, 4);
    *p++ = 53; *p++ = 1; *p++ = (unsigned char)type;
    p = opt32(p, 54, f->addr);
    if (type != NAK) {
        if (lease_time) {
            p = opt32(p, 51, lease_time);
            p = opt32(p, 58, lease_time / 2);
            p = opt32(p, 59, lease_time / 8 * 7);
        }
        p = opt32(p, 1, n->mask);
        p = opt32(p, 3, n->have_routers ? n->routers : f->addr);
        long *dns = n->dns;
        int nd = n->ndns;
        long own[1];
        if (!n->have_dns) {
            if (router_dns || !nresolv) { own[0] = f->addr; dns = own; nd = 1; }
            else { dns = resolv_dns; nd = nresolv; }
        }
        if (nd) {
            *p++ = 6; *p++ = (unsigned char)(4 * nd);
            for (int i = 0; i < nd; i++) { put32(p, dns[i]); p += 4; }
        }
        if (n->domain[0]) {
            int len = (int)strlen(n->domain);
            *p++ = 15; *p++ = (unsigned char)len;
            for (int i = 0; i < len; i++) *p++ = (unsigned char)n->domain[i];
        }
    }
    *p++ = 255;
    long len = p - b < 300 ? 300 : p - b;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(68);
    /* a client with an address of its own (renewing, INFORM) hears it
     * directly; one without one hears a broadcast */
    long dest = m->ciaddr && type != NAK ? m->ciaddr : BCAST;
    to.sin_addr.s_addr = htonl((in_addr_t)dest);
    if (sendto(f->fd, b, len, 0, (struct sockaddr *)&to, sizeof to) != len)
        say(LOG_WARNING, "%s: sending to %s: %s", f->name, ip(dest), strerror(errno));
}

static const char *names[] = { "", "DISCOVER", "OFFER", "REQUEST", "DECLINE", "ACK", "NAK", "RELEASE", "INFORM" };

static void handle(struct iface *f, struct msg *m)
{
    struct net *n = f->net;
    long t = now();
    const char *who = m->name[0] ? m->name : "-";
    if (m->giaddr) return;                     /* relayed: not served here */
    switch (m->type) {
    case DISCOVER: {
        long a = choose(n, f, m->mac, m->requested);
        if (!a) { say(LOG_WARNING, "DHCPDISCOVER from %s via %s: no free address", macstr(m->mac), f->name); return; }
        if (!fixed_of_mac(n, m->mac)) record(a, m->mac, t + OFFER_HOLD, 1, m->name);
        say(LOG_INFO, "DHCPOFFER of %s to %s (%s) via %s", ip(a), macstr(m->mac), who, f->name);
        send_reply(f, m, OFFER, a, n->lease_time);
        return;
    }
    case REQUEST: {
        if (m->server && m->server != f->addr) {   /* it took another server's offer */
            struct lease *l = lease_of_mac(n, m->mac);
            if (l && l->offered) l->ends = 0;
            return;
        }
        long a = m->requested ? m->requested : m->ciaddr;
        struct host *h = fixed_of_mac(n, m->mac);
        int ok = a && netpart(a, n->mask) == n->addr && (h ? h->addr == a : free_for(n, f, a, m->mac));
        if (!ok) {
            /* a client of another network or of a lease we do not know:
             * only when it asked us (or nobody in particular) */
            if (a && (m->server || netpart(a, n->mask) != n->addr || !in_range(n, a) || lease_live(lease_of_addr(a)))) {
                say(LOG_NOTICE, "DHCPNAK on %s to %s (%s) via %s", ip(a), macstr(m->mac), who, f->name);
                send_reply(f, m, NAK, 0, 0);
            }
            return;
        }
        if (!h) {
            record(a, m->mac, t + n->lease_time, 0, m->name);
            save_leases();
        }
        say(LOG_NOTICE, "DHCPACK on %s to %s (%s) via %s", ip(a), macstr(m->mac), who, f->name);
        send_reply(f, m, ACK, a, n->lease_time);
        return;
    }
    case RELEASE: {
        struct lease *l = lease_of_addr(m->ciaddr);
        if (l && !memcmp(l->mac, m->mac, 6)) {
            l->ends = 0;
            save_leases();
            say(LOG_NOTICE, "DHCPRELEASE of %s from %s (%s) via %s", ip(m->ciaddr), macstr(m->mac), who, f->name);
        }
        return;
    }
    case DECLINE: {
        if (!m->requested || !in_range(n, m->requested)) return;
        struct lease *l = record(m->requested, m->mac, t + n->lease_time, 0, 0);
        if (l) { l->declined = 1; save_leases(); }
        say(LOG_WARNING, "DHCPDECLINE of %s from %s via %s: set aside", ip(m->requested), macstr(m->mac), f->name);
        return;
    }
    case INFORM:
        if (!m->ciaddr) return;
        say(LOG_INFO, "DHCPINFORM from %s (%s) via %s", ip(m->ciaddr), macstr(m->mac), f->name);
        send_reply(f, m, ACK, 0, 0);
        return;
    }
}

/* ---------------- interfaces ---------------- */

static int open_iface(struct iface *f)
{
    struct ifreq r;
    f->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (f->fd < 0) return -1;
    memset(&r, 0, sizeof r);
    strcpy(r.ifr_name, f->name);
    if (ioctl(f->fd, SIOCGIFADDR, &r) < 0) return -1;
    f->addr = r.ifr_v[0];
    if (ioctl(f->fd, SIOCGIFNETMASK, &r) < 0) return -1;
    f->mask = r.ifr_v[0];
    if (!f->addr) { errno = EADDRNOTAVAIL; return -1; }
    for (int i = 0; i < nnets; i++)
        if (nets[i].mask == f->mask && netpart(f->addr, f->mask) == nets[i].addr) f->net = &nets[i];
    if (!f->net) {
        fprintf(stderr, "dhcpd: %s: %s/%s has no subnet in %s\n", f->name, ip(f->addr), ip(f->mask), conffile);
        errno = 0;
        return -1;
    }
    memset(&r, 0, sizeof r);
    strcpy(r.ifr_name, f->name);
    return ioctl(f->fd, SIOCDHCPD, &r);
}

static void on_term(int s) { (void)s; stopping = 1; }

int main(int argc, char **argv)
{
    int check = 0, c;
    while ((c = getopt(argc, argv, "c:dl:nr")) != -1) {
        if (c == 'c') conffile = optarg;
        else if (c == 'd') foreground = 1;
        else if (c == 'l') leasefile = optarg;
        else if (c == 'n') check = 1;
        else if (c == 'r') router_dns = 1;
        else goto usage;
    }
    if (parse_conf() < 0) return 1;
    if (check) return 0;
    if (optind == argc) goto usage;
    for (int i = optind; i < argc; i++) {
        if (nifs == MAXIF || strlen(argv[i]) >= IFNAMSIZ) goto usage;
        strcpy(ifs[nifs].name, argv[i]);
        nifs++;
    }
    openlog("dhcpd", LOG_PID | LOG_CONS, LOG_DAEMON);   /* the console when there is no syslogd */
    for (int i = 0; i < nifs; i++)
        if (open_iface(&ifs[i]) < 0) {
            if (errno) fprintf(stderr, "dhcpd: %s: %s\n", ifs[i].name, strerror(errno));
            return 1;
        }
    read_resolv();
    load_leases();
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < nifs; i++)
        say(LOG_NOTICE, "serving %s/%s on %s", ip(ifs[i].net->addr), ip(ifs[i].net->mask), ifs[i].name);
    struct pollfd p[MAXIF];
    while (!stopping) {
        for (int i = 0; i < nifs; i++) { p[i].fd = ifs[i].fd; p[i].events = POLLIN; p[i].revents = 0; }
        follow_clock();
        int r = poll(p, nifs, 10000);
        if (r < 0) {
            if (errno == EINTR) continue;
            say(LOG_ERR, "poll: %s", strerror(errno));
            return 1;
        }
        for (int i = 0; i < nifs; i++) {
            if (!(p[i].revents & POLLIN)) continue;
            unsigned char b[1500];
            int n = (int)recv(ifs[i].fd, b, sizeof b, 0);
            struct msg m;
            follow_clock();
            if (n > 0 && parse_msg(b, n, &m) == 0) handle(&ifs[i], &m);
        }
    }
    say(LOG_NOTICE, "stopping");
    return 0;
usage:
    fprintf(stderr, "usage: dhcpd [-dnr] [-c file] [-l file] interface ...\n");
    return 2;
}
