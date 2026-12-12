/* dnsfwd [-d] [-a ADDRESS]... - a DNS forwarder for the machines of the
 * networks this one is on: a router's LAN asks it, it asks the name
 * servers of /etc/resolv.conf (those DHCP gave the WAN side) and keeps
 * the answers for their time to live.
 *
 * It listens on port 53, UDP and TCP, of every address (or of each -a
 * ADDRESS), and answers only clients on a directly connected network or
 * this machine: not an open resolver for the world on a WAN address.
 * A UDP query goes to the first server under an ID of its own; one that
 * stays unanswered for two seconds goes to the next, and after the last
 * the client gets SERVFAIL. The answer goes back under the client's ID.
 * Positive and negative answers (NOERROR with answers, NXDOMAIN) are
 * kept up to 512 of them, for the least TTL in them (at most a day;
 * NXDOMAIN and empty answers a minute), and served from the cache with
 * their TTLs counted down. A TCP connection is served by a child of its
 * own, over TCP to the servers. /etc/resolv.conf is read again when it
 * changes; its loopback servers and this machine's own addresses are
 * skipped, so a resolv.conf naming the forwarder itself cannot loop.
 *
 * -d logs every query to stderr. Wire octets occupy one char on either
 * machine. */
#include <arpa/inet.h>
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
#include <sys/stat.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

#define MAXLISTEN 4
#define MAXSERV 3
#define MAXPEND 64
#define MAXCACHE 512
#define MAXMSG 1232                    /* answers over UDP: the EDNS-safe size */
#define TIMEOUT_MS 2000
#define MAXIF 8

struct pending {
    int used, server;
    unsigned char cid[2], uid[2];
    struct sockaddr_in client;
    int ufd;                           /* the listening socket it came in on */
    long sent;
    int qlen;
    unsigned char q[512];
};
struct entry {
    int used, len;
    long stored, expires;              /* uptime in ms */
    char key[300];
    unsigned char msg[MAXMSG];
};

static long servers[MAXSERV];
static int nservers;
static long own[MAXIF], ownmask[MAXIF];
static int nown;
static struct pending pend[MAXPEND];
static struct entry cache[MAXCACHE];
static int debug, upfd, randfd;
static long resolv_mtime = -1;
static char scratch[300];              /* a question's key nobody reads */

static void say(int level, const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    syslog(level, "%s", b);
    if (debug) fprintf(stderr, "dnsfwd: %s\n", b);
}

static char *ip(long a)
{
    static char b[2][16];
    static int k;
    struct in_addr x;
    x.s_addr = htonl((in_addr_t)a);           /* dnsfwd's numbers are host order */
    k = !k;
    snprintf(b[k], sizeof b[k], "%s", inet_ntoa(x));
    return b[k];
}

static long ms(void) { return uptime(); }

/* this machine's addresses and their networks */
static void read_ifaces(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    nown = 0;
    if (fd < 0) return;
    for (int i = 1; i <= 16 && nown < MAXIF; i++) {
        struct ifreq r;
        memset(&r, 0, sizeof r);
        r.ifr_v[0] = i;
        if (ioctl(fd, SIOCGIFNAME, &r) < 0) continue;
        if (ioctl(fd, SIOCGIFADDR, &r) < 0 || !r.ifr_v[0]) continue;
        own[nown] = r.ifr_v[0];
        if (ioctl(fd, SIOCGIFNETMASK, &r) < 0) continue;
        ownmask[nown++] = r.ifr_v[0];
    }
    close(fd);
}

static int local_client(long a)
{
    if (a / 16777216 == 127) return 1;
    for (int i = 0; i < nown; i++) {
        long span = 4294967296L - ownmask[i];
        if (span > 0 && a - a % span == own[i] - own[i] % span) return 1;
    }
    return 0;
}

static void read_resolv(void)
{
    struct stat st;
    if (stat("/etc/resolv.conf", &st) < 0 || (long)st.st_mtime == resolv_mtime) return;
    resolv_mtime = (long)st.st_mtime;
    read_ifaces();
    FILE *f = fopen("/etc/resolv.conf", "r");
    if (!f) return;
    char l[128];
    int n = 0;
    while (fgets(l, sizeof l, f) && n < MAXSERV) {
        char a[64];
        struct in_addr x;
        if (sscanf(l, "nameserver %63s", a) != 1 || !inet_aton(a, &x) || ntohl(x.s_addr) / 16777216 == 127) continue;
        int self = 0;
        long sv = (long)ntohl(x.s_addr);
        for (int i = 0; i < nown; i++) if (own[i] == sv) self = 1;
        if (!self) servers[n++] = sv;
    }
    fclose(f);
    nservers = n;
    char list[64] = "";
    for (int i = 0; i < n; i++) snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", i ? " " : "", ip(servers[i]));
    say(LOG_NOTICE, n ? "servers: %s" : "no name servers in /etc/resolv.conf%s", list);
}

/* ---------------- messages ---------------- */

static int get16(const unsigned char *p) { return p[0] * 256 + p[1]; }
static long get32(const unsigned char *p) { return ((p[0] * 256L + p[1]) * 256 + p[2]) * 256 + p[3]; }
static void put16(unsigned char *p, int v) { p[0] = (unsigned char)(v / 256 % 256); p[1] = (unsigned char)(v % 256); }
static void put32(unsigned char *p, long v) { for (int i = 3; i >= 0; i--) { p[i] = (unsigned char)(v % 256); v /= 256; } }

/* past a name at p (labels or a compression pointer): the offset, or -1 */
static int skip_name(const unsigned char *m, int n, int at)
{
    for (int hops = 0; hops < 128; hops++) {
        if (at >= n) return -1;
        int c = m[at];
        if (c == 0) return at + 1;
        if (c >= 192) return at + 2 <= n ? at + 2 : -1;
        if (c > 63) return -1;
        at += c + 1;
    }
    return -1;
}

/* the question as a cache key (lower-case name, type, class) and its
 * end; -1 if the message has not exactly one */
static int question(const unsigned char *m, int n, char *key, int keymax)
{
    if (n < 12 || get16(m + 4) != 1) return -1;
    int at = 12, k = 0;
    for (;;) {
        if (at >= n) return -1;
        int c = m[at++];
        if (c == 0) break;
        if (c > 63 || at + c > n || k + c + 2 >= keymax) return -1;
        for (int i = 0; i < c; i++) {
            int ch = m[at + i];
            key[k++] = (char)(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch == 0 ? 1 : ch);
        }
        key[k++] = '.';
        at += c;
    }
    if (at + 4 > n || k + 16 >= keymax) return -1;
    snprintf(key + k, (size_t)(keymax - k), "/%d/%d", get16(m + at), get16(m + at + 2));
    return at + 4;
}

/* the least TTL of the answer's records, or -1 if one is unreadable;
 * with age > 0, count each TTL down by it */
static long ttls(unsigned char *m, int n, long age)
{
    int at = question(m, n, scratch, sizeof scratch);
    if (at < 0) return -1;
    int rrs = get16(m + 6) + get16(m + 8) + get16(m + 10);
    long least = -1;
    for (int i = 0; i < rrs; i++) {
        at = skip_name(m, n, at);
        if (at < 0 || at + 10 > n) return -1;
        int type = get16(m + at);
        long ttl = get32(m + at + 4);
        int len = get16(m + at + 8);
        if (type != 41) {                       /* OPT has no TTL of its own */
            if (least < 0 || ttl < least) least = ttl;
            if (age > 0) put32(m + at + 4, ttl > age ? ttl - age : 0);
        }
        at += 10 + len;
        if (at > n) return -1;
    }
    return least;
}

static void cache_put(const char *key, const unsigned char *m, int n)
{
    int rcode = m[3] % 16, answers = get16(m + 6);
    if (m[2] / 2 % 2 || n > MAXMSG || (rcode != 0 && rcode != 3)) return;   /* truncated, or an error */
    unsigned char tmp[MAXMSG];
    memcpy(tmp, m, (size_t)n);
    long ttl = ttls(tmp, n, 0);
    if (rcode == 3 || !answers) ttl = 60;
    if (ttl <= 0) return;
    if (ttl > 86400) ttl = 86400;
    long t = ms();
    int slot = -1;
    for (int i = 0; i < MAXCACHE; i++) {
        if (cache[i].used && !strcmp(cache[i].key, key)) { slot = i; break; }
        if (slot < 0 && (!cache[i].used || cache[i].expires <= t)) slot = i;
    }
    if (slot < 0) {                          /* full of live ones: the soonest to expire goes */
        slot = 0;
        for (int i = 1; i < MAXCACHE; i++) if (cache[i].expires < cache[slot].expires) slot = i;
    }
    struct entry *e = &cache[slot];
    e->used = 1;
    snprintf(e->key, sizeof e->key, "%s", key);
    memcpy(e->msg, m, (size_t)n);
    e->len = n;
    e->stored = t;
    e->expires = t + ttl * 1000;
}

static int cache_get(const char *key, unsigned char *out)
{
    long t = ms();
    for (int i = 0; i < MAXCACHE; i++) {
        struct entry *e = &cache[i];
        if (!e->used || strcmp(e->key, key)) continue;
        if (e->expires <= t) { e->used = 0; return -1; }
        memcpy(out, e->msg, (size_t)e->len);
        ttls(out, e->len, (t - e->stored) / 1000);
        return e->len;
    }
    return -1;
}

static void servfail(int fd, const unsigned char *q, int n, struct sockaddr_in *to)
{
    unsigned char r[512];
    int len = question(q, n, scratch, sizeof scratch);
    if (len < 0) len = 12;
    memcpy(r, q, (size_t)len);
    r[2] = (unsigned char)(128 | (q[2] % 128 / 8 * 8) | (q[2] % 2));   /* QR, the opcode, RD */
    r[3] = (unsigned char)(128 | 2);                                    /* RA, SERVFAIL */
    put16(r + 6, 0); put16(r + 8, 0); put16(r + 10, 0);
    if (len == 12) put16(r + 4, 0);
    sendto(fd, r, len, 0, (struct sockaddr *)to, sizeof *to);
}

/* ---------------- UDP ---------------- */

static void send_upstream(struct pending *p)
{
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = htonl((in_addr_t)servers[p->server]);
    memcpy(p->q, p->uid, 2);
    sendto(upfd, p->q, p->qlen, 0, (struct sockaddr *)&to, sizeof to);
    p->sent = ms();
}

static void query(int fd)
{
    unsigned char m[512], out[MAXMSG];
    char key[300];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    int n = (int)recvfrom(fd, m, sizeof m, 0, (struct sockaddr *)&from, &fl);
    if (n < 12 || m[2] >= 128) return;                         /* not a query */
    read_resolv();
    if (!local_client((long)ntohl(from.sin_addr.s_addr))) {
        say(LOG_WARNING, "refused a query from %s: not on a connected network", ip((long)ntohl(from.sin_addr.s_addr)));
        return;
    }
    int qend = question(m, n, key, sizeof key);
    if (qend < 0) { servfail(fd, m, n, &from); return; }
    int len = cache_get(key, out);
    if (len > 0) {
        memcpy(out, m, 2);
        if (debug) say(LOG_DEBUG, "%s %s: cached", ip((long)ntohl(from.sin_addr.s_addr)), key);
        sendto(fd, out, len, 0, (struct sockaddr *)&from, sizeof from);
        return;
    }
    if (!nservers) { servfail(fd, m, n, &from); return; }
    /* the client asking again (same address, port, id and question)
     * while its first query is out: the answer to that one goes to it
     * anyway, so this is not sent upstream a second time */
    for (int i = 0; i < MAXPEND; i++) {
        struct pending *w = &pend[i];
        if (w->used && w->qlen == n && !memcmp(w->cid, m, 2) && !memcmp(w->q + 2, m + 2, (size_t)n - 2) &&
            w->client.sin_addr.s_addr == from.sin_addr.s_addr && w->client.sin_port == from.sin_port) {
            if (debug) say(LOG_DEBUG, "%s %s: asked again, already waiting", ip((long)ntohl(from.sin_addr.s_addr)), key);
            return;
        }
    }
    struct pending *p = 0;
    for (int i = 0; i < MAXPEND && !p; i++) if (!pend[i].used) p = &pend[i];
    if (!p) { servfail(fd, m, n, &from); return; }             /* too many at once */
    memset(p, 0, sizeof *p);
    p->used = 1;
    memcpy(p->cid, m, 2);
    if (read(randfd, p->uid, 2) != 2) { p->uid[0] = (unsigned char)(ms() % 256); p->uid[1] = (unsigned char)(ms() / 256 % 256); }
    p->client = from;
    p->ufd = fd;
    memcpy(p->q, m, (size_t)n);
    p->qlen = n;
    if (debug) say(LOG_DEBUG, "%s %s: asking %s", ip((long)ntohl(from.sin_addr.s_addr)), key, ip(servers[0]));
    send_upstream(p);
}

static void answer(void)
{
    unsigned char m[MAXMSG + 512];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    int n = (int)recvfrom(upfd, m, sizeof m, 0, (struct sockaddr *)&from, &fl);
    if (n < 12 || m[2] < 128 || ntohs(from.sin_port) != 53) return;
    for (int i = 0; i < MAXPEND; i++) {
        struct pending *p = &pend[i];
        if (!p->used || memcmp(p->uid, m, 2) || servers[p->server] != (long)ntohl(from.sin_addr.s_addr)) continue;
        char key[300], qkey[300];
        if (question(m, n, key, sizeof key) < 0 || question(p->q, p->qlen, qkey, sizeof qkey) < 0 || strcmp(key, qkey))
            return;                                            /* not the question asked */
        cache_put(key, m, n);
        memcpy(m, p->cid, 2);
        sendto(p->ufd, m, n, 0, (struct sockaddr *)&p->client, sizeof p->client);
        p->used = 0;
        return;
    }
}

static void expire(void)
{
    long t = ms();
    for (int i = 0; i < MAXPEND; i++) {
        struct pending *p = &pend[i];
        if (!p->used || t - p->sent < TIMEOUT_MS) continue;
        if (++p->server < nservers) send_upstream(p);
        else {
            memcpy(p->q, p->cid, 2);
            servfail(p->ufd, p->q, p->qlen, &p->client);
            p->used = 0;
        }
    }
}

/* ---------------- TCP (a child per connection) ---------------- */

static int readall(int fd, unsigned char *b, int n)
{
    for (int got = 0; got < n;) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 5000) <= 0) return -1;
        long k = read(fd, b + got, (size_t)(n - got));
        if (k <= 0) return -1;
        got += (int)k;
    }
    return 0;
}

static int writeall(int fd, const unsigned char *b, int n)
{
    for (int done = 0; done < n;) {
        long k = write(fd, b + done, (size_t)(n - done));
        if (k <= 0) return -1;
        done += (int)k;
    }
    return 0;
}

static void tcp_client(int c)
{
    static unsigned char q[2 + 65535], r[2 + 65535];
    for (;;) {
        if (readall(c, q, 2) < 0) return;
        int n = get16(q);
        if (n < 12 || readall(c, q + 2, n) < 0) return;
        int done = 0;
        for (int s = 0; s < nservers && !done; s++) {
            int u = socket(AF_INET, SOCK_STREAM, 0);
            struct sockaddr_in to;
            memset(&to, 0, sizeof to);
            to.sin_family = AF_INET;
            to.sin_port = htons(53);
            to.sin_addr.s_addr = htonl((in_addr_t)servers[s]);
            if (u >= 0 && connect(u, (struct sockaddr *)&to, sizeof to) == 0 && writeall(u, q, n + 2) == 0 &&
                readall(u, r, 2) == 0 && get16(r) >= 12 && readall(u, r + 2, get16(r)) == 0 && !memcmp(r + 2, q + 2, 2)) {
                done = writeall(c, r, get16(r) + 2) == 0 ? 1 : -1;
            }
            if (u >= 0) close(u);
        }
        if (done <= 0) return;
    }
}

static void on_chld(int s) { (void)s; while (waitpid(-1, 0, WNOHANG) > 0) {} }

int main(int argc, char **argv)
{
    long addrs[MAXLISTEN];
    int naddrs = 0, c;
    while ((c = getopt(argc, argv, "a:d")) != -1) {
        struct in_addr x;
        if (c == 'd') debug = 1;
        else if (c == 'a' && naddrs < MAXLISTEN && inet_aton(optarg, &x)) addrs[naddrs++] = (long)ntohl(x.s_addr);
        else goto usage;
    }
    if (optind != argc) goto usage;
    if (!naddrs) addrs[naddrs++] = INADDR_ANY;
    openlog("dnsfwd", LOG_PID | LOG_CONS, LOG_DAEMON);  /* the console when there is no syslogd */
    int ufd[MAXLISTEN], tfd[MAXLISTEN];
    for (int i = 0; i < naddrs; i++) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(53);
        a.sin_addr.s_addr = htonl((in_addr_t)addrs[i]);
        int one = 1;
        ufd[i] = socket(AF_INET, SOCK_DGRAM, 0);
        tfd[i] = socket(AF_INET, SOCK_STREAM, 0);
        if (ufd[i] < 0 || tfd[i] < 0) { fprintf(stderr, "dnsfwd: socket: %s\n", strerror(errno)); return 1; }
        setsockopt(tfd[i], SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(ufd[i], (struct sockaddr *)&a, sizeof a) < 0 || bind(tfd[i], (struct sockaddr *)&a, sizeof a) < 0 ||
            listen(tfd[i], 8) < 0) {
            fprintf(stderr, "dnsfwd: %s port 53: %s\n", ip(addrs[i]), strerror(errno));
            return 1;
        }
    }
    upfd = socket(AF_INET, SOCK_DGRAM, 0);
    randfd = open("/dev/urandom", O_RDONLY);
    if (upfd < 0) { fprintf(stderr, "dnsfwd: socket: %s\n", strerror(errno)); return 1; }
    signal(SIGCHLD, on_chld);
    signal(SIGPIPE, SIG_IGN);
    read_resolv();
    say(LOG_NOTICE, "listening on port 53 (%d address%s)", naddrs, naddrs == 1 ? "" : "es");
    struct pollfd p[2 * MAXLISTEN + 1];
    for (;;) {
        int k = 0;
        for (int i = 0; i < naddrs; i++) { p[k].fd = ufd[i]; p[k].events = POLLIN; p[k++].revents = 0; }
        for (int i = 0; i < naddrs; i++) { p[k].fd = tfd[i]; p[k].events = POLLIN; p[k++].revents = 0; }
        p[k].fd = upfd; p[k].events = POLLIN; p[k++].revents = 0;
        int r = poll(p, k, 500);
        if (r < 0 && errno != EINTR) { say(LOG_ERR, "poll: %s", strerror(errno)); return 1; }
        if (r > 0) {
            for (int i = 0; i < naddrs; i++) if (p[i].revents & POLLIN) query(ufd[i]);
            for (int i = 0; i < naddrs; i++) {
                if (!(p[naddrs + i].revents & POLLIN)) continue;
                struct sockaddr_in from;
                socklen_t fl = sizeof from;
                int cfd = accept(tfd[i], (struct sockaddr *)&from, &fl);
                if (cfd < 0) continue;
                read_resolv();
                if (!local_client((long)ntohl(from.sin_addr.s_addr))) { close(cfd); continue; }
                if (fork() == 0) {
                    for (int j = 0; j < naddrs; j++) { close(ufd[j]); close(tfd[j]); }
                    tcp_client(cfd);
                    _exit(0);
                }
                close(cfd);
            }
            if (p[k - 1].revents & POLLIN) answer();
        }
        expire();
    }
usage:
    fprintf(stderr, "usage: dnsfwd [-d] [-a address]...\n");
    return 2;
}
