/* socket.c - sockets, Internet addresses and the resolver.
 *
 * Every socket call is socketcall(n, args) (TRAP 64; os/kernel/net.c).
 * Names resolve through /etc/hosts, then DNS: an A query over UDP to
 * each nameserver in /etc/resolv.conf (10.0.2.3 by default, the
 * emulator's gateway), three tries a second apart.
 */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <strings.h>
#include <unistd.h>

long _socketcall(long n, long *args);

static long sc(long n, long a, long b, long c, long d, long e, long f)
{
    long v[6];
    v[0] = a; v[1] = b; v[2] = c; v[3] = d; v[4] = e; v[5] = f;
    return _socketcall(n, v);
}

int socket(int family, int type, int proto) { return (int)sc(1, family, type, proto, 0, 0, 0); }
int bind(int fd, const struct sockaddr *a, socklen_t n) { return (int)sc(2, fd, (long)a, n, 0, 0, 0); }
int connect(int fd, const struct sockaddr *a, socklen_t n) { return (int)sc(3, fd, (long)a, n, 0, 0, 0); }
int listen(int fd, int backlog) { return (int)sc(4, fd, backlog, 0, 0, 0, 0); }
int accept(int fd, struct sockaddr *a, socklen_t *n) { return (int)sc(5, fd, (long)a, (long)n, 0, 0, 0); }
int getsockname(int fd, struct sockaddr *a, socklen_t *n) { return (int)sc(6, fd, (long)a, (long)n, 0, 0, 0); }
int getpeername(int fd, struct sockaddr *a, socklen_t *n) { return (int)sc(7, fd, (long)a, (long)n, 0, 0, 0); }
int shutdown(int fd, int how) { return (int)sc(13, fd, how, 0, 0, 0, 0); }
int socketpair(int family, int type, int proto, int sv[2]) { return (int)sc(8, family, type, proto, (long)sv, 0, 0); }

/* the peer's user and group (BSD): SO_PEERCRED of a unix-domain socket */
int getpeereid(int fd, uid_t *uid, gid_t *gid)
{
    struct ucred c;
    socklen_t n = sizeof c;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n) < 0) return -1;
    *uid = c.uid;
    *gid = c.gid;
    return 0;
}

ssize_t sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *a, socklen_t alen)
{
    return sc(11, fd, (long)buf, (long)n, flags, (long)a, alen);
}

ssize_t recvfrom(int fd, void *buf, size_t n, int flags, struct sockaddr *a, socklen_t *alen)
{
    return sc(12, fd, (long)buf, (long)n, flags, (long)a, (long)alen);
}

ssize_t send(int fd, const void *buf, size_t n, int flags) { return sendto(fd, buf, n, flags, 0, 0); }
ssize_t recv(int fd, void *buf, size_t n, int flags) { return recvfrom(fd, buf, n, flags, 0, 0); }

int setsockopt(int fd, int level, int name, const void *val, socklen_t len)
{
    if (level != SOL_SOCKET || (name != SO_RCVTIMEO && name != SO_SNDTIMEO)) return 0;
    long ms = 0;
    if (val && len >= (socklen_t)(2 * sizeof(long))) {     /* struct timeval */
        long *tv = (long *)val;
        ms = tv[0] * 1000 + tv[1] / 1000;
    }
    return (int)sc(14, fd, level, name, (long)&ms, sizeof ms, 0);
}

int getsockopt(int fd, int level, int name, void *val, socklen_t *len)
{
    if (level == SOL_SOCKET && name == SO_PEERCRED)        /* the kernel's: AF_UNIX */
        return (int)sc(15, fd, level, name, (long)val, (long)len, 0);
    if (val && len && *len >= (socklen_t)sizeof(int)) {
        *(int *)val = 0;                       /* SO_ERROR: connect reports its own */
        *len = sizeof(int);
    }
    return 0;
}

/* ---- addresses ---- */

/* a.b.c.d, and the old short forms: a.b.c (c is 16 bits), a.b (b is
 * 24 bits), a (32 bits); so 127.1 is 127.0.0.1 */
int inet_aton(const char *s, struct in_addr *a)
{
    long part[4];
    int n = 0;
    for (;;) {
        long v = 0;
        int digits = 0;
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (*s++ - '0');
            if (v > 4294967295L || ++digits > 10) return 0;
        }
        if (!digits || n == 4) return 0;
        part[n++] = v;
        if (!*s) break;
        if (*s++ != '.') return 0;
    }
    long v = part[n - 1], max = n == 1 ? 4294967295L : n == 2 ? 16777215 : n == 3 ? 65535 : 255;
    if (v > max) return 0;
    for (int i = 0; i < n - 1; i++) {
        if (part[i] > 255) return 0;
        long w = 1;
        for (int k = i; k < 3; k++) w *= 256;
        v += part[i] * w;
    }
    if (a) a->s_addr = v;
    return 1;
}

in_addr_t inet_addr(const char *s)
{
    struct in_addr a;
    return inet_aton(s, &a) ? a.s_addr : INADDR_NONE;
}

const char *inet_ntop(int family, const void *a, char *dst, socklen_t n)
{
    if (family != AF_INET) { errno = EAFNOSUPPORT; return 0; }
    long v = ((const struct in_addr *)a)->s_addr;
    char b[INET_ADDRSTRLEN];
    snprintf(b, sizeof b, "%ld.%ld.%ld.%ld", v / 16777216 % 256, v / 65536 % 256, v / 256 % 256, v % 256);
    if ((socklen_t)strlen(b) >= n) { errno = ENOSPC; return 0; }
    strcpy(dst, b);
    return dst;
}

char *inet_ntoa(struct in_addr a)
{
    static char b[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &a, b, sizeof b);
    return b;
}

int inet_pton(int family, const char *s, void *a)
{
    if (family != AF_INET) { errno = EAFNOSUPPORT; return -1; }
    return inet_aton(s, (struct in_addr *)a);
}

/* ---- the resolver ---- */

int h_errno;

static int hosts_lookup(const char *name, long *addr)
{
    FILE *f = fopen("/etc/hosts", "r");
    char line[256];
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *ip, *w;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || !*p || *p == '\n') continue;
        ip = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
        if (*p) *p++ = 0;
        for (;;) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p || *p == '\n' || *p == '#') break;
            w = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
            if (*p) *p++ = 0;
            struct in_addr a;
            if (!strcasecmp(w, name) && inet_aton(ip, &a)) { *addr = a.s_addr; fclose(f); return 1; }
        }
    }
    fclose(f);
    return 0;
}

static int nameservers(long *ns, int max)
{
    FILE *f = fopen("/etc/resolv.conf", "r");
    char line[256], *p;
    int n = 0;
    if (f) {
        while (n < max && fgets(line, sizeof line, f)) {
            if (strncmp(line, "nameserver", 10)) continue;
            for (p = line + 10; *p == ' ' || *p == '\t'; p++) ;
            char *e = p;
            while (*e && *e != '\n' && *e != ' ') e++;
            *e = 0;
            struct in_addr a;
            if (inet_aton(p, &a)) ns[n++] = a.s_addr;
        }
        fclose(f);
    }
    if (!n) ns[n++] = 167772675;               /* 10.0.2.3 */
    return n;
}

/* one A query; 1 found, 0 no such name, -1 no answer */
static int dns_query(long ns, const char *name, long *addr)
{
    char q[300];
    unsigned char r[512];                /* the answer's bytes */
    int n = 0, id = (int)(getpid() * 7 + uptime()) % 65536;
    q[n++] = (char)(id / 256); q[n++] = (char)(id % 256);
    q[n++] = 1; q[n++] = 0;                    /* recursion desired */
    q[n++] = 0; q[n++] = 1;                    /* one question */
    memset(q + n, 0, 6); n += 6;
    for (const char *p = name; *p;) {
        const char *e = strchr(p, '.');
        int k = e ? (int)(e - p) : (int)strlen(p);
        if (k == 0 || k > 63 || n + k + 6 > (int)sizeof q) return 0;
        q[n++] = (char)k;
        memcpy(q + n, p, k);
        n += k;
        p += k;
        if (*p == '.') p++;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;                    /* type A */
    q[n++] = 0; q[n++] = 1;                    /* class IN */
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = 53;
    sa.sin_addr.s_addr = ns;
    int result = -1;
    for (int tries = 0; tries < 3 && result < 0; tries++) {
        if (sendto(fd, q, n, 0, (struct sockaddr *)&sa, sizeof sa) < 0) break;
        struct pollfd pf;
        pf.fd = fd;
        pf.events = POLLIN;
        long started = uptime(), left;
        while ((left = 1000 - (uptime() - started)) > 0 && poll(&pf, 1, (int)left) > 0) {
            long m = recv(fd, r, sizeof r, 0);
            if (m < 12 || (r[0] & 255) * 256 + (r[1] & 255) != id) continue;
            int rcode = r[3] % 16, qd = r[4] * 256 + r[5], an = r[6] * 256 + r[7];
            if (rcode == 3) { result = 0; break; }
            if (rcode) break;
            long i = 12;
            for (int k = 0; k < qd && i < m; k++) {   /* skip the questions */
                while (i < m && r[i] && r[i] < 192) i += r[i] + 1;
                i += i < m && r[i] >= 192 ? 2 : 1;
                i += 4;
            }
            for (int k = 0; k < an && i + 10 < m; k++) {
                while (i < m && r[i] && r[i] < 192) i += r[i] + 1;
                i += i < m && r[i] >= 192 ? 2 : 1;
                if (i + 10 > m) break;
                int type = r[i] * 256 + r[i + 1], len = r[i + 8] * 256 + r[i + 9];
                i += 10;
                if (type == 1 && len == 4 && i + 4 <= m) {
                    *addr = ((r[i] * 256L + r[i + 1]) * 256 + r[i + 2]) * 256 + r[i + 3];
                    result = 1;
                    break;
                }
                i += len;
            }
            if (result < 0) result = 0;
            break;
        }
    }
    close(fd);
    return result;
}

/* a name or a dotted address: 0 found, else an EAI_ code */
static int resolve(const char *name, long *addr)
{
    struct in_addr a;
    long ns[3];
    if (inet_aton(name, &a)) { *addr = a.s_addr; return 0; }
    if (!strcmp(name, "localhost")) { *addr = INADDR_LOOPBACK; return 0; }
    if (hosts_lookup(name, addr)) return 0;
    int n = nameservers(ns, 3), again = 0;
    for (int i = 0; i < n; i++) {
        int r = dns_query(ns[i], name, addr);
        if (r == 1) return 0;
        if (r < 0) again = 1;
    }
    return again ? EAI_AGAIN : EAI_NONAME;
}

struct hostent *gethostbyaddr(const void *addr, socklen_t len, int family)
{
    (void)addr; (void)len; (void)family;
    h_errno = HOST_NOT_FOUND;
    return 0;
}

struct hostent *gethostbyname(const char *name)
{
    static struct hostent h;
    static char hname[256];
    static long addr;
    static char *list[2], *aliases[1];
    int r = resolve(name, &addr);
    if (r) { h_errno = r == EAI_AGAIN ? TRY_AGAIN : HOST_NOT_FOUND; return 0; }
    snprintf(hname, sizeof hname, "%s", name);
    list[0] = (char *)&addr;
    list[1] = 0;
    aliases[0] = 0;
    h.h_name = hname;
    h.h_aliases = aliases;
    h.h_addrtype = AF_INET;
    h.h_length = sizeof(long);
    h.h_addr_list = list;
    return &h;
}

int getaddrinfo(const char *host, const char *serv, const struct addrinfo *hints, struct addrinfo **res)
{
    long addr = 0, port = 0;
    int type = hints ? hints->ai_socktype : 0, flags = hints ? hints->ai_flags : 0;
    if (hints && hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET) return EAI_FAMILY;
    if (serv) {
        char *e;
        port = strtol(serv, &e, 10);
        if (*e || port < 0 || port > 65535) {
            if (!strcmp(serv, "http")) port = 80;
            else if (!strcmp(serv, "ssh")) port = 22;
            else if (!strcmp(serv, "domain")) port = 53;
            else if (!strcmp(serv, "https")) port = 443;
            else return EAI_SERVICE;
        }
    }
    if (host) {
        if (flags & AI_NUMERICHOST) {
            struct in_addr a;
            if (!inet_aton(host, &a)) return EAI_NONAME;
            addr = a.s_addr;
        } else {
            int r = resolve(host, &addr);
            if (r) return r;
        }
    } else addr = flags & AI_PASSIVE ? INADDR_ANY : INADDR_LOOPBACK;
    struct addrinfo *ai = calloc(1, sizeof(struct addrinfo) + sizeof(struct sockaddr_in));
    if (!ai) return EAI_MEMORY;
    struct sockaddr_in *sa = (struct sockaddr_in *)(ai + 1);
    sa->sin_family = AF_INET;
    sa->sin_port = (int)port;
    sa->sin_addr.s_addr = addr;
    ai->ai_family = AF_INET;
    ai->ai_socktype = type ? type : SOCK_STREAM;
    ai->ai_protocol = hints ? hints->ai_protocol : 0;
    ai->ai_addrlen = sizeof(struct sockaddr_in);
    ai->ai_addr = (struct sockaddr *)sa;
    if (host && (flags & AI_CANONNAME)) ai->ai_canonname = strdup(host);
    *res = ai;
    return 0;
}

void freeaddrinfo(struct addrinfo *ai)
{
    while (ai) {
        struct addrinfo *n = ai->ai_next;
        free(ai->ai_canonname);
        free(ai);
        ai = n;
    }
}

const char *gai_strerror(int e)
{
    return e == EAI_NONAME ? "Name or service not known" : e == EAI_AGAIN ? "Temporary failure in name resolution" :
           e == EAI_SERVICE ? "Servname not supported" : e == EAI_FAMILY ? "Address family not supported" :
           e == EAI_MEMORY ? "Out of memory" : "Name resolution failed";
}

int getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, socklen_t hlen,
                char *serv, socklen_t slen, int flags)
{
    const struct sockaddr_in *in = (const struct sockaddr_in *)sa;
    if (sa->sa_family != AF_INET) return EAI_FAMILY;
    if (host && hlen && !inet_ntop(AF_INET, &in->sin_addr, host, hlen)) return EAI_SYSTEM;
    if (serv && slen) snprintf(serv, slen, "%d", in->sin_port);
    return 0;
}
