/* tynet.c - Tryton's socket and select modules (os/include/tryton.h,
 * docs/TRYTON.md) over libc's sockets. A socket's bytes go through its
 * io hooks when it has them (TLS, ports/tls). Errors
 * raise the OSError subclass for the errno, as CPython does; a
 * timeout raises TimeoutError("timed out"). Addresses are
 * tuple[str, int]: ("127.0.0.1", 80). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/un.h>
#include <tryton.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* text and buffers: never scanned by the collector */
static void *nalloc(long n) { return ty_gcleaf(n); }

void (*ty_tls_free)(void *tls);

/* a socket that is collected while open: its fd is closed, as CPython
 * closes it (without TLS's close_notify); nothing here may allocate */
void ty_sockfin(void *p)
{
    TySock *s = p;
    if (s->fd >= 0) close((int)s->fd);
    s->fd = -1;
    if (s->tls && ty_tls_free) ty_tls_free(s->tls);
    s->tls = 0;
}

static void oserr(void) { ty_raise(ty_oserror(errno, 0)); }

static void timedout(void) { ty_fail("TimeoutError", "timed out"); }

static TySock *live(TySock *s)
{
    if (!s) ty_fatal("UnboundLocalError", "a socket variable is used before it is assigned");
    if (s->fd < 0) ty_raise(ty_oserror(EBADF, 0));
    return s;
}

static TySock *newsock(long fd, long type, long timeout)
{
    TySock *s = ty_gcfin(sizeof(TySock), ty_sockfin);
    memset(s, 0, sizeof *s);
    s->fd = fd;
    s->type = type;
    s->timeout = timeout;
    return s;
}

/* wait until fd is ready for events, or raise TimeoutError */
static void ready(TySock *s, long events)
{
    if (s->timeout < 0) return;
    if (s->timeout == 0) {
        errno = EAGAIN;
        struct pollfd p;
        p.fd = s->fd;
        p.events = events;
        p.revents = 0;
        if (poll(&p, 1, 0) > 0) return;
        oserr();
    }
    struct pollfd p;
    p.fd = s->fd;
    p.events = events;
    p.revents = 0;
    int r = poll(&p, 1, (int)s->timeout);
    if (r < 0) oserr();
    if (r == 0) timedout();
}

TySock *ty_socket(long family, long type)
{
    if (family != AF_INET && family != AF_UNIX) ty_fatal("NotImplementedError", "socket(): Tryton v1 has AF_INET and AF_UNIX only");
    if (type != SOCK_STREAM && type != SOCK_DGRAM) ty_fatal("NotImplementedError", "socket(): Tryton v1 has SOCK_STREAM and SOCK_DGRAM only");
    int fd = socket((int)family, (int)type, 0);
    if (fd < 0) oserr();
    TySock *s = newsock(fd, type, -1);
    s->family = family;
    return s;
}

/* ---- AF_UNIX: addresses are paths ---- */

static socklen_t unaddr(char *path, struct sockaddr_un *a)
{
    long n = strlen(path);
    if (n >= (long)sizeof a->sun_path) ty_raise(ty_exnew("OSError", "AF_UNIX path too long", "'AF_UNIX path too long'"));
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    memcpy(a->sun_path, path, n);
    return (socklen_t)(sizeof(sa_family_t) + n + 1);
}

/* the path in an address the kernel gave back: "" when it has none */
static char *unpath(struct sockaddr_un *a, socklen_t n)
{
    long k = (long)n - (long)sizeof(sa_family_t), i = 0;
    char *p = nalloc(k > 0 ? k + 1 : 1);
    while (i < k && a->sun_path[i]) { p[i] = a->sun_path[i]; i++; }
    p[i] = 0;
    return p;
}

TyList *ty_socketpair(long type)
{
    int sv[2];
    if (type != SOCK_STREAM && type != SOCK_DGRAM) ty_fatal("NotImplementedError", "socketpair(): Tryton v1 has SOCK_STREAM and SOCK_DGRAM only");
    if (socketpair(AF_UNIX, (int)type, 0, sv) < 0) oserr();
    TySock *a = newsock(sv[0], type, -1), *b = newsock(sv[1], type, -1);
    a->family = b->family = AF_UNIX;
    return ty_lit(2, (long)a, (long)b);
}

long ty_sconnectu(TySock *s, char *path)
{
    struct sockaddr_un a;
    socklen_t n = unaddr(path, &a);
    if (connect((int)live(s)->fd, (struct sockaddr *)&a, n) < 0) ty_raise(ty_oserror(errno, 0));
    return 0;
}

long ty_sbindu(TySock *s, char *path)
{
    struct sockaddr_un a;
    socklen_t n = unaddr(path, &a);
    if (bind((int)live(s)->fd, (struct sockaddr *)&a, n) < 0) oserr();
    return 0;
}

/* (conn, the client's path: "" when it has none) */
TyList *ty_sacceptu(TySock *s)
{
    struct sockaddr_un a;
    socklen_t n = sizeof a;
    ready(live(s), POLLIN);
    memset(&a, 0, sizeof a);
    int fd = accept((int)s->fd, (struct sockaddr *)&a, &n);
    if (fd < 0) oserr();
    TySock *c = newsock(fd, s->type, s->timeout);
    c->family = AF_UNIX;
    return ty_lit(2, (long)c, (long)unpath(&a, n));
}

long ty_ssendtou(TySock *s, TyBytes *b, char *path)
{
    struct sockaddr_un a;
    socklen_t an = unaddr(path, &a);
    ready(live(s), POLLOUT);
    long n = sendto((int)s->fd, b->v, b->len, MSG_NOSIGNAL, (struct sockaddr *)&a, an);
    if (n < 0) oserr();
    return n;
}

static void bytes_only(TyBytes *b);

TyList *ty_srecvfromu(TySock *s, long n)
{
    struct sockaddr_un a;
    socklen_t alen = sizeof a;
    if (n < 0) ty_fail("ValueError", "negative buffersize in recvfrom");
    TyBytes *b = ty_bnew(n);
    ready(live(s), POLLIN);
    memset(&a, 0, sizeof a);
    long got = recvfrom((int)s->fd, b->v, n, 0, (struct sockaddr *)&a, &alen);
    if (got < 0) oserr();
    b->len = got;
    bytes_only(b);
    return ty_lit(2, (long)b, (long)unpath(&a, alen));
}

char *ty_snameu(TySock *s, long peer)
{
    struct sockaddr_un a;
    socklen_t n = sizeof a;
    memset(&a, 0, sizeof a);
    int r = peer ? getpeername((int)live(s)->fd, (struct sockaddr *)&a, &n) : getsockname((int)live(s)->fd, (struct sockaddr *)&a, &n);
    if (r < 0) oserr();
    return unpath(&a, n);
}

/* a unix socket carries trytes; a bytes holds 0..255 (docs/TRYTON-NET.md) */
static void bytes_only(TyBytes *b)
{
    for (long i = 0; i < b->len; i++)
        if (b->v[i] > 255)
            ty_fatal("ValueError", "recv(): a unix socket brought a tryte outside 0..255, which bytes cannot hold");
}

/* socket.create_connection((host, port), timeout): seconds, -1 for None */
TySock *ty_create_connection(TyList *addr, long timeout)
{
    TySock *s = ty_socket(AF_INET, SOCK_STREAM);
    TyTry t;
    ty_push(&t);
    if (!setjmp(t.jb)) {
        ty_ssettimeout(s, timeout);
        ty_sconnect(s, addr);
        ty_pop(&t);
    } else {
        ty_sclose(s);
        ty_raise(ty_cur);
    }
    return s;
}

/* ("host", port) -> sockaddr_in; "" is any address */
static void sockaddr(TyList *addr, struct sockaddr_in *a)
{
    char *host = (char *)addr->v[0];
    long port = addr->v[1];
    if (port < 0 || port > 65535) ty_fail("OverflowError", "bind(): port must be 0-65535.");
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_port = htons((int)port);
    if (!*host) { a->sin_addr.s_addr = htonl(INADDR_ANY); return; }
    if (inet_aton(host, &a->sin_addr)) return;
    struct hostent *h = gethostbyname(host);
    if (!h) ty_raise(ty_exos("gaierror", 8, "nodename nor servname provided, or not known", 0));
    memcpy(&a->sin_addr, h->h_addr_list[0], h->h_length);
}

static TyList *addrtuple(struct sockaddr_in *a)
{
    char buf[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &a->sin_addr, buf, sizeof buf)) oserr();
    char *host = nalloc(strlen(buf) + 1);
    strcpy(host, buf);
    return ty_lit(2, (long)host, (long)ntohs(a->sin_port));
}

long ty_sconnect(TySock *s, TyList *addr)
{
    struct sockaddr_in a;
    sockaddr(addr, &a);
    if (connect((int)live(s)->fd, (struct sockaddr *)&a, sizeof a) < 0) oserr();
    return 0;
}

long ty_sbind(TySock *s, TyList *addr)
{
    struct sockaddr_in a;
    sockaddr(addr, &a);
    if (bind((int)live(s)->fd, (struct sockaddr *)&a, sizeof a) < 0) oserr();
    return 0;
}

long ty_slisten(TySock *s, long backlog)
{
    if (listen((int)live(s)->fd, (int)backlog) < 0) oserr();
    return 0;
}

/* (conn, (host, port)) */
TyList *ty_saccept(TySock *s)
{
    /* an AF_UNIX listener that a socket.socket annotation took (either
     * family passes as one): accepted as one, its peer as ("", 0) */
    if (live(s)->family == AF_UNIX) {
        TyList *p = ty_sacceptu(s);
        char *empty = nalloc(1);
        empty[0] = 0;
        return ty_lit(2, ty_lget(p, 0), (long)ty_lit(2, (long)empty, 0));
    }
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    ready(live(s), POLLIN);
    int fd = accept((int)s->fd, (struct sockaddr *)&a, &n);
    if (fd < 0) oserr();
    return ty_lit(2, (long)newsock(fd, s->type, s->timeout), (long)addrtuple(&a));
}

/* one send or recv on the fd, waiting as the timeout says */
long ty_socksend(TySock *s, unsigned char *buf, long n)
{
    ready(live(s), POLLOUT);
    long r = send((int)s->fd, buf, n, MSG_NOSIGNAL);
    ty_check_interrupt();                        /* a Ctrl-C (term.interrupts) while it waited */
    if (r < 0) oserr();
    return r;
}

long ty_sockrecv(TySock *s, unsigned char *buf, long n)
{
    ready(live(s), POLLIN);
    long r = recv((int)s->fd, buf, n, 0);
    ty_check_interrupt();                        /* even when the wait ended as an empty read */
    if (r < 0) oserr();
    if (s->family == AF_UNIX) {                  /* trytes: only bytes may come into a bytes */
        TyBytes b;
        b.len = r;
        b.v = buf;
        bytes_only(&b);
    }
    return r;
}

/* the same through the socket's io (TLS) */
long ty_sread(TySock *s, unsigned char *buf, long n)
{
    if (!n) return 0;
    return live(s)->io ? s->io->recv(s, buf, n) : ty_sockrecv(s, buf, n);
}

void ty_swriteall(TySock *s, unsigned char *buf, long n)
{
    for (long off = 0; off < n;)
        off += live(s)->io ? s->io->send(s, buf + off, n - off) : ty_socksend(s, buf + off, n - off);
}

long ty_ssend(TySock *s, TyBytes *b)
{
    if (live(s)->io) return s->io->send(s, b->v, b->len);
    return ty_socksend(s, b->v, b->len);
}

long ty_ssendall(TySock *s, TyBytes *b)
{
    ty_swriteall(s, b->v, b->len);
    return 0;
}

long ty_ssendto(TySock *s, TyBytes *b, TyList *addr)
{
    struct sockaddr_in a;
    sockaddr(addr, &a);
    ready(live(s), POLLOUT);
    long n = sendto((int)s->fd, b->v, b->len, MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof a);
    if (n < 0) oserr();
    return n;
}

static void bufsize(long n)
{
    if (n < 0) ty_fail("ValueError", "negative buffersize in recv");
}

TyBytes *ty_srecv(TySock *s, long n)
{
    bufsize(n);
    TyBytes *b = ty_bnew(n);
    b->len = ty_sread(s, b->v, n);
    return b;
}

/* (data, (host, port)) */
TyList *ty_srecvfrom(TySock *s, long n)
{
    struct sockaddr_in a;
    socklen_t alen = sizeof a;
    bufsize(n);
    TyBytes *b = ty_bnew(n);
    ready(live(s), POLLIN);
    memset(&a, 0, sizeof a);
    long got = recvfrom((int)s->fd, b->v, n, 0, (struct sockaddr *)&a, &alen);
    if (got < 0) oserr();
    b->len = got;
    return ty_lit(2, (long)b, (long)addrtuple(&a));
}

long ty_ssettimeout(TySock *s, long seconds)
{
    if (seconds < -1) ty_fail("ValueError", "Timeout value out of range");
    live(s)->timeout = seconds < 0 ? -1 : seconds * 1000;
    return 0;
}

long ty_ssetsockopt(TySock *s, long level, long opt, long v)
{
    int iv = (int)v;
    if (setsockopt((int)live(s)->fd, (int)level, (int)opt, &iv, sizeof iv) < 0) oserr();
    return 0;
}

TyList *ty_sname(TySock *s, long peer)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    memset(&a, 0, sizeof a);
    int r = peer ? getpeername((int)live(s)->fd, (struct sockaddr *)&a, &n) : getsockname((int)live(s)->fd, (struct sockaddr *)&a, &n);
    if (r < 0) oserr();
    return addrtuple(&a);
}

long ty_sfileno(TySock *s) { return s->fd; }

long ty_sshutdown(TySock *s, long how)
{
    if (shutdown((int)live(s)->fd, (int)how) < 0) oserr();
    return 0;
}

/* close() waits for the socket's makefile() objects to be closed */
long ty_sclose(TySock *s)
{
    if (!s || s->fd < 0) return 0;
    if (s->refs > 0) { s->closing = 1; return 0; }
    if (s->io && s->io->close) s->io->close(s);
    close((int)s->fd);
    s->fd = -1;
    return 0;
}

/* version() and cipher() of an SSLSocket */
char *ty_sinfo(TySock *s, long what)
{
    if (!live(s)->io || !s->io->info) ty_fatal("AttributeError", "a plain socket has no version() or cipher()");
    return s->io->info(s, what);
}

TyList *ty_scipher(TySock *s)
{
    char *name = ty_sinfo(s, 1);
    return ty_lit(3, (long)name, (long)ty_sinfo(s, 0), strstr(name, "128") ? 128L : 256L);
}

char *ty_gethostbyname(char *name)
{
    struct sockaddr_in a;
    TyList *t = ty_lit(2, (long)name, 0L);
    sockaddr(t, &a);
    return (char *)addrtuple(&a)->v[0];
}

/* select.select(r, w, x, timeout): timeout in seconds, -1 for none. A
 * socket in more than one list is one pollfd (poll takes at most the
 * soft RLIMIT_NOFILE of them) */
TyList *ty_select(TyList *r, TyList *w, TyList *x, long timeout)
{
    long n = r->len + w->len + x->len, k = 0, np = 0;
    struct pollfd *p = nalloc(n * sizeof(struct pollfd));
    long *at = nalloc(n * sizeof(long));            /* entry k's pollfd */
    TyList *lists[3];
    lists[0] = r;
    lists[1] = w;
    lists[2] = x;
    short want[3] = { POLLIN, POLLOUT, POLLPRI };
    for (int l = 0; l < 3; l++)
        for (long i = 0; i < lists[l]->len; i++, k++) {
            long fd = live((TySock *)lists[l]->v[i])->fd, j = 0;
            while (j < np && p[j].fd != fd) j++;
            if (j == np) { p[j].fd = fd; p[j].events = 0; p[j].revents = 0; np++; }
            p[j].events |= want[l];
            at[k] = j;
        }
    if (poll(p, np, timeout < 0 ? -1 : (int)(timeout * 1000)) < 0) oserr();
    TyList *res = ty_lit(3, (long)ty_lnew(0), (long)ty_lnew(0), (long)ty_lnew(0));
    k = 0;
    for (int l = 0; l < 3; l++)
        for (long i = 0; i < lists[l]->len; i++, k++)
            if (p[at[k]].revents & (want[l] | POLLERR | POLLHUP | POLLNVAL))
                ty_lappend((TyList *)res->v[l], lists[l]->v[i]);
    return res;
}

