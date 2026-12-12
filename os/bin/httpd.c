/* httpd [-p PORT] [-d DIR] [-u USER] [-F PREFIX=ADDR]... [-t SECS] - a
 * small HTTP/1.0 file server and FastCGI client:
 * GET and HEAD of files under DIR (default /var/www, else the current
 * directory), directory listings, one child process per connection.
 * With -u it binds its port (below 1024 only root may) and then runs as
 * USER, with that user's group and supplementary groups: the service
 * runs it as httpd (/etc/rc.d/httpd).
 * -F routes a path prefix to a FastCGI responder (unix:/path or
 * host:port), the longest match wins; POST, PUT and DELETE reach only
 * FastCGI routes, other methods stay 501 and files stay GET/HEAD. -t is
 * the seconds a FastCGI exchange may take (default 30, then 504).
 * A file with trytes outside 0..255 (a program, say) goes out in the
 * byte view, marked "Content-Encoding: x-tbytes"; wget decodes it.
 * GET /health answers 200 with the system's state in JSON (for a
 * monitor on the host: trivm -N 8080:80, curl 127.0.0.1:8080/health). */
#include <errno.h>
#include <stdio.h>
#include <sys/utsname.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <tbytes.h>
#include <pwd.h>
#include <grp.h>
#include <limits.h>
#include <syslog.h>

#define MAXF 16                  /* -F routes */
#define HEADMAX 16384            /* a request's head */
#define CONF "/etc/httpd.conf"   /* the system's settings, read when there; -f names another */
#define BASECONF "/usr/etc/httpd.conf"   /* else the base's defaults (sysupdate keeps them current) */
#define APPMAX 16384             /* an app's answer head */

static int tbenc;                      /* this reply is in the byte view */
static char *method = "-", *target = "-";
static char peer_ip[16];
static int peer_port;
static char root[PATH_MAX];            /* DIR, its real path */
static char *fprefix[MAXF], *faddr[MAXF];
static int nfcgi;
static int port = 80;
static unsigned fcgi_secs = 30;
static long max_body = 64L * 1024 * 1024;   /* a FastCGI request's body; 0: no limit */
static char *index_name = "index.html";
static int listing = 1, health_on = 1;
static volatile sig_atomic_t timedout;

/* all of b out: a socket may take only part of it at a time */
static int writeall(int c, char *b, long n)
{
    while (n > 0) {
        long k = write(c, b, n);
        if (k < 0 && errno == EINTR && !timedout) continue;
        if (k <= 0) return -1;
        b += k;
        n -= k;
    }
    return 0;
}

/* does path stay under DIR once its links are followed? */
static int inside(char *path)
{
    char real[PATH_MAX];
    size_t n = strlen(root);
    if (!realpath(path, real)) return 0;
    return !strcmp(root, "/") || (!strncmp(real, root, n) && (real[n] == '/' || !real[n]));
}


static void reply(int c, int code, char *what, char *type, long len)
{
    int npath = strcspn(target, "?");
    if (npath > 240) npath = 240;
    syslog(code >= 500 ? LOG_ERR : LOG_INFO, "%s %s %.*s %d",
           peer_ip, method, npath, target, code);
    char h[256];
    int n = snprintf(h, sizeof h, "HTTP/1.0 %d %s\r\nServer: trinix-httpd\r\nContent-Type: %s\r\n", code, what, type);
    if (tbenc) n += snprintf(h + n, sizeof h - n, "Content-Encoding: x-tbytes\r\n");
    if (len >= 0) n += snprintf(h + n, sizeof h - n, "Content-Length: %ld\r\n", len);
    n += snprintf(h + n, sizeof h - n, "Connection: close\r\n\r\n");
    writeall(c, h, n);
}

/* the answer for a plain error reply; len counts the body */
static void fail(int c, int head, int code, char *what)
{
    alarm(0);
    char msg[64];
    int n = snprintf(msg, sizeof msg, "%d %s\n", code, what);
    reply(c, code, what, "text/plain", n);
    if (!head) writeall(c, msg, n);
}

static char *mime(char *p)
{
    char *e = strrchr(p, '.');
    if (!e) return "application/octet-stream";
    if (!strcmp(e, ".html") || !strcmp(e, ".htm")) return "text/html";
    if (!strcmp(e, ".txt") || !strcmp(e, ".c") || !strcmp(e, ".h") || !strcmp(e, ".md")) return "text/plain";
    return "application/octet-stream";
}

/* the first line of a /proc file, or "" */
static char *proc_line(char *path, char *buf, int n, char *prefix)
{
    FILE *f = fopen(path, "r");
    buf[0] = 0;
    if (!f) return buf;
    while (fgets(buf, n, f))
        if (!prefix || !strncmp(buf, prefix, strlen(prefix))) break;
    fclose(f);
    buf[strcspn(buf, "\n")] = 0;
    return buf;
}

static void health(int c, int head)
{
    char up[128], la[128], mt[128], mf[128], body[512];
    char u0[32] = "0", l1[16] = "0", l5[16] = "0", l15[16] = "0", procs[32] = "0/0";
    long total = 0, avail = 0;
    sscanf(proc_line("/proc/uptime", up, sizeof up, 0), "%31s", u0);
    sscanf(proc_line("/proc/loadavg", la, sizeof la, 0), "%15s %15s %15s %31s", l1, l5, l15, procs);
    sscanf(proc_line("/proc/meminfo", mt, sizeof mt, "MemTotal"), "MemTotal: %ld", &total);
    sscanf(proc_line("/proc/meminfo", mf, sizeof mf, "MemFree"), "MemFree: %ld", &avail);
    /* memory is in the machine's own unit: trytes on trivm, bytes elsewhere */
    struct utsname un;
    if (uname(&un) < 0) strcpy(un.machine, "unknown");
    const char *unit = !strcmp(un.machine, "trivm") ? "trytes" : "bytes";
    int n = snprintf(body, sizeof body,
        "{\"status\": \"ok\", \"machine\": \"%s\", \"uptime_s\": %s, \"load\": [%s, %s, %s], "
        "\"procs\": \"%s\", \"mem_total\": %ld, \"mem_free\": %ld, \"mem_unit\": \"%s\"}\n",
        un.machine, u0, l1, l5, l15, procs, total, avail, unit);
    reply(c, 200, "OK", "application/json", n);
    if (!head) writeall(c, body, n);
}

/* ---------------- FastCGI ----------------
 * httpd is the client, the app the responder: BEGIN_REQUEST (role 1,
 * keep-conn off), the CGI/1.1 PARAMS, the body in STDIN, then read
 * STDOUT/STDERR until END_REQUEST. One connection per request. */

static void onalarm(int sig) { (void)sig; timedout = 1; }

/* Every byte of the protocol is masked to 0..255: on trivm a char is a
 * tryte, (char)357 stays 357, and AF_UNIX carries trytes as they are,
 * so an unmasked length read as a byte elsewhere was 357, not 101. */
static void putlen(char **p, long n)
{
    if (n < 128) *(*p)++ = (char)n;
    else {
        *(*p)++ = (char)(((n >> 24) & 127) | 0x80);
        *(*p)++ = (char)((n >> 16) & 255);
        *(*p)++ = (char)((n >> 8) & 255);
        *(*p)++ = (char)(n & 255);
    }
}

/* a FastCGI record: an 8-byte header, then the content */
static int sendrec(int s, int type, int rid, char *content, long len)
{
    char h[8];
    h[0] = 1; h[1] = (char)type;
    h[2] = (char)((rid >> 8) & 255); h[3] = (char)(rid & 255);
    h[4] = (char)((len >> 8) & 255); h[5] = (char)(len & 255);
    h[6] = 0; h[7] = 0;
    return writeall(s, h, 8) < 0 || (len && writeall(s, content, len) < 0) ? -1 : 0;
}

/* a name=value CGI parameter into the PARAMS buffer */
static char *putparam(char *p, char *name, char *value)
{
    putlen(&p, strlen(name));
    putlen(&p, strlen(value));
    memcpy(p, name, strlen(name));
    p += strlen(name);
    memcpy(p, value, strlen(value));
    return p + strlen(value);
}

/* the longest -F prefix path (the query may follow) belongs to, or -1 */
static int froute(char *path)
{
    int best = -1;
    size_t bl = 0;
    for (int i = 0; i < nfcgi; i++) {
        size_t n = strlen(fprefix[i]);
        if (n == 1 && fprefix[i][0] == '/') n = 0;      /* "/" routes every path */
        if (n > bl || (n == bl && best < 0))
            if (n == 0 || (!strncmp(path, fprefix[i], n) &&
                (path[n] == '/' || path[n] == '?' || !path[n]))) {
                best = i;
                bl = n;
            }
    }
    return best;
}

/* connect to a responder: unix:/path or host:port; -1 on failure */
static int fconnect(char *addr)
{
    if (!strncmp(addr, "unix:", 5)) {
        struct sockaddr_un un;
        memset(&un, 0, sizeof un);
        un.sun_family = AF_UNIX;
        if (strlen(addr + 5) >= sizeof un.sun_path) return -1;
        strcpy(un.sun_path, addr + 5);
        int s = socket(AF_UNIX, SOCK_STREAM, 0);
        if (s < 0) return -1;
        if (connect(s, (struct sockaddr *)&un, sizeof un) < 0) { close(s); return -1; }
        return s;
    }
    char *colon = strrchr(addr, ':');
    if (!colon) return -1;
    char host[256];
    if (colon - addr >= (long)sizeof host) return -1;
    memcpy(host, addr, colon - addr);
    host[colon - addr] = 0;
    struct hostent *h = gethostbyname(host);
    if (!h || !h->h_addr_list[0]) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)atoi(colon + 1));
    memcpy(&sa.sin_addr, h->h_addr_list[0], sizeof sa.sin_addr);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) { close(s); return -1; }
    return s;
}

/* read exactly n bytes; -1 at EOF, error or timeout */
static int readn(int s, char *b, long n)
{
    while (n > 0) {
        long k = read(s, b, n);
        if (k < 0 && errno == EINTR && !timedout) continue;
        if (k <= 0) return -1;
        b += k;
        n -= k;
    }
    return 0;
}

/* the value of header NAME in [h, hend), copied into val; 0 if absent */
static char *headerget(char *h, char *hend, char *name, char *val, long vsz)
{
    long nl = strlen(name);
    for (char *l = h; l < hend; ) {
        char *le = memchr(l, '\n', hend - l);
        if (!le) le = hend;
        char *colon = memchr(l, ':', le - l);
        if (colon && colon - l == nl && !strncasecmp(l, name, nl)) {
            char *v = colon + 1, *e = le;
            while (v < e && (*v == ' ' || *v == '\t')) v++;
            while (e > v && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
            long n = e - v < vsz - 1 ? e - v : vsz - 1;
            memcpy(val, v, n);
            val[n] = 0;
            return val;
        }
        l = le + 1;
    }
    return 0;
}

/* STDERR record content: whole lines to syslog, the rest kept */
static void errlog(char *buf, long *np)
{
    for (;;) {
        char *e = memchr(buf, '\n', *np);
        if (!e) return;
        *e = 0;
        syslog(LOG_ERR, "fcgi: %s", buf);
        memmove(buf, e + 1, *np - (e - buf) - 1);
        *np -= e - buf + 1;
    }
}

static char *reasons[] = { "OK", "Created", "Accepted", "No Content", "Moved Permanently",
    "Found", "See Other", "Not Modified", "Bad Request", "Unauthorized", "Forbidden",
    "Not Found", "Method Not Allowed", "Conflict", "Length Required", "Payload Too Large",
    "Internal Server Error", "Not Implemented", "Bad Gateway", "Service Unavailable",
    "Gateway Timeout" };
static int reasoncodes[] = { 200, 201, 202, 204, 301, 302, 303, 304, 400, 401, 403,
    404, 405, 409, 411, 413, 500, 501, 502, 503, 504 };

static char *reason(int code)
{
    for (unsigned i = 0; i < sizeof reasoncodes / sizeof reasoncodes[0]; i++)
        if (reasoncodes[i] == code) return reasons[i];
    return "Status";
}

/* serve this request through the FastCGI responder the path routed to */
static void fcgi_serve(int c, int i, char *u, char *ver, char *headers, char *hend,
                       char *body, long got, long blen)
{
    char *prefix = fprefix[i];
    int head = !strcmp(method, "HEAD");
    int s = fconnect(faddr[i]);
    if (s < 0) { fail(c, head, timedout ? 504 : 502, timedout ? "Gateway Timeout" : "Bad Gateway"); return; }

    /* CGI/1.1 parameters, then every request header as HTTP_NAME */
    static char par[65536];
    char *p = par;
    char vbuf[128];
    p = putparam(p, "REQUEST_METHOD", method);
    p = putparam(p, "REQUEST_URI", u);
    p = putparam(p, "SERVER_PROTOCOL", *ver ? ver : "HTTP/1.0");
    p = putparam(p, "SCRIPT_NAME", prefix);
    /* PATH_INFO is the path minus the prefix and the query */
    {
        char *pi = u + strlen(prefix);
        char *end = pi + strcspn(pi, "?");
        char save = *end;
        *end = 0;
        p = putparam(p, "PATH_INFO", pi);
        *end = save;
    }
    {
        char *q = strchr(u, '?');
        p = putparam(p, "QUERY_STRING", q ? q + 1 : "");
    }
    p = putparam(p, "GATEWAY_INTERFACE", "CGI/1.1");
    p = putparam(p, "SERVER_SOFTWARE", "trinix-httpd");
    p = putparam(p, "REMOTE_ADDR", peer_ip);
    snprintf(vbuf, sizeof vbuf, "%d", peer_port);
    p = putparam(p, "REMOTE_PORT", vbuf);
    {
        char name[128] = "";
        gethostname(name, sizeof name - 1);
        p = putparam(p, "SERVER_NAME", name);
    }
    snprintf(vbuf, sizeof vbuf, "%d", port);
    p = putparam(p, "SERVER_PORT", vbuf);
    /* headers: Content-Type/Length become CONTENT_*, the rest HTTP_* */
    for (char *l = headers; l < hend; ) {
        char *le = memchr(l, '\n', hend - l);
        if (!le) le = hend;
        char *colon = memchr(l, ':', le - l);
        if (colon) {
            char hn[128], hval[1024], *v = colon + 1, *e = le;
            long nln = colon - l < (long)sizeof hn - 6 ? colon - l : (long)sizeof hn - 6;
            while (v < e && (*v == ' ' || *v == '\t')) v++;
            while (e > v && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
            long n = e - v < (long)sizeof hval - 1 ? e - v : (long)sizeof hval - 1;
            memcpy(hval, v, n);
            hval[n] = 0;
            if (colon - l == 12 && !strncasecmp(l, "Content-Type", 12))
                p = putparam(p, "CONTENT_TYPE", hval);
            else if (!(colon - l == 14 && !strncasecmp(l, "Content-Length", 14))) {
                for (long j = 0; j < nln; j++)
                    hn[j] = l[j] == '-' ? '_' : (l[j] >= 'a' && l[j] <= 'z' ? l[j] - 'a' + 'A' : l[j]);
                hn[nln] = 0;
                char hname[140];
                snprintf(hname, sizeof hname, "HTTP_%s", hn);
                p = putparam(p, hname, hval);
            }
        }
        l = le + 1;
    }
    snprintf(vbuf, sizeof vbuf, "%ld", blen);
    p = putparam(p, "CONTENT_LENGTH", vbuf);

    /* BEGIN_REQUEST, PARAMS (split as needed, an empty one ends them),
     * STDIN (an empty one ends it too); one connection per request */
    char *out = 0;
    if (sendrec(s, 1, 1, "\0\1\0\0\0\0\0", 8) < 0) goto dead;   /* role 1, no keep-conn */
    for (char *q = par; ; ) {
        long n = p - q > 65535 ? 65535 : p - q;
        if (sendrec(s, 4, 1, q, n) < 0) goto dead;
        q += n;
        if (n == 0) break;
    }
    /* the body as it comes: what came with the head, then the rest from
     * the client in records, never all of it in memory */
    for (long off = 0; off < got; ) {
        long n = got - off > 65535 ? 65535 : got - off;
        if (sendrec(s, 5, 1, body + off, n) < 0) goto dead;
        off += n;
    }
    static char chunk[32768];
    for (long left = blen - got; left > 0; ) {
        long n = left > (long)sizeof chunk ? (long)sizeof chunk : left;
        alarm(fcgi_secs);
        long k = read(c, chunk, n);
        alarm(0);
        if (k <= 0) { close(s); fail(c, head, timedout ? 504 : 400, timedout ? "Gateway Timeout" : "Bad Request"); return; }
        if (sendrec(s, 5, 1, chunk, k) < 0) goto dead;
        left -= k;
    }
    if (sendrec(s, 5, 1, "", 0) < 0) goto dead;
    alarm(fcgi_secs);                   /* the app has this long to answer (504) */

    /* the reply: buffer STDOUT until its head is complete (a Status
     * line, headers, a blank line, then the body), then stream it on */
    char ebuf[4096];
    long on = 0, en = 0;
    int sent = 0, done = 0;
    out = malloc(APPMAX);
    if (!out) goto dead;
    while (!done) {
            char rh[8];
            if (readn(s, rh, 8) < 0) goto dead;
            long clen = ((unsigned char)rh[4] << 8) | (unsigned char)rh[5];
            long pad = (unsigned char)rh[6];
            char *content = malloc(clen ? clen : 1);
            if (!content || readn(s, content, clen) < 0) { free(content); goto dead; }
            for (long z = 0; z < pad; z++) { char t; if (readn(s, &t, 1) < 0) { free(content); goto dead; } }
            if (rh[1] == 6) {          /* STDOUT */
                if (sent) {
                    if (!head && clen && writeall(c, content, clen) < 0) { free(content); free(out); close(s); return; }
                } else {
                    /* a record is bigger than the head buffer: keep only
                     * what fits; if the head ends inside it, the rest of
                     * this record already is body to stream */
                    long take = clen < APPMAX - 1 - on ? clen : APPMAX - 1 - on;
                    memcpy(out + on, content, take);
                    on += take;
                    out[on] = 0;
                    char *e = strstr(out, "\r\n\r\n");
                    int w = 4;
                    if (!e) { e = strstr(out, "\n\n"); w = 2; }
                    if (e) {
                        int code = 200, loc = 0;
                        char *bp = e + w;       /* the body starts here */
                        /* Status names the code, Location alone makes it a
                         * redirect; every other line is a header to forward */
                        for (char *l = out; l < e; ) {
                            char *le = memchr(l, '\n', e - l);
                            if (!le) le = e;
                            long ll = le - l;
                            while (ll > 0 && l[ll - 1] == '\r') ll--;
                            if (ll >= 7 && !strncasecmp(l, "Status:", 7)) code = atoi(l + 7);
                            else if (ll >= 9 && !strncasecmp(l, "Location:", 9)) loc = 1;
                            l = le + 1;
                        }
                        if (code == 200 && loc) code = 302;
                        syslog(LOG_INFO, "%s %s %.*s %d", peer_ip, method, 240, target, code);
                        char status[64];
                        int sn = snprintf(status, sizeof status, "HTTP/1.0 %d %s\r\n", code, reason(code));
                        writeall(c, status, sn);
                        for (char *l = out; l < e; ) {
                            char *le = memchr(l, '\n', e - l);
                            if (!le) le = e;
                            long ll = le - l;
                            while (ll > 0 && l[ll - 1] == '\r') ll--;
                            if (ll > 0 && !(ll >= 7 && !strncasecmp(l, "Status:", 7))) {
                                writeall(c, l, ll);
                                writeall(c, "\r\n", 2);
                            }
                            l = le + 1;
                        }
                        writeall(c, "Server: trinix-httpd\r\nConnection: close\r\n\r\n", 43);
                        if (!head && bp < out + on) writeall(c, bp, out + on - bp);
                        if (!head && take < clen) writeall(c, content + take, clen - take);
                        sent = 1;
                    } else if (take < clen) {
                        /* the head alone is over APPMAX */
                        free(content);
                        goto dead;
                    }
                }
            } else if (rh[1] == 7) {   /* STDERR: whole lines to syslog */
                if (en + clen > (long)sizeof ebuf) en = 0;
                memcpy(ebuf + en, content, clen);
                en += clen;
                errlog(ebuf, &en);
            } else if (rh[1] == 3)     /* END_REQUEST */
                done = 1;
            free(content);
    }
    if (en) { ebuf[en] = 0; syslog(LOG_ERR, "fcgi: %s", ebuf); }
    free(out);
    close(s);
    if (!sent) goto nosend;
    return;
  dead:
    free(out);
  nosend:
    close(s);
    fail(c, head, timedout ? 504 : 502, timedout ? "Gateway Timeout" : "Bad Gateway");
}

/* ---------------- the connection ---------------- */

static void serve(int c)
{
    static char req[HEADMAX];
    char line[512];
    long n = 0, k;
    char *hend = 0;
    while (n < (long)sizeof req - 1 && (k = read(c, req + n, sizeof req - 1 - n)) > 0) {
        n += k;
        req[n] = 0;
        if ((hend = strstr(req, "\r\n\r\n")) || (hend = strstr(req, "\n\n"))) break;
    }
    req[n] = 0;
    if (!hend) { fail(c, 0, 400, "Bad Request"); return; }
    char *m = req, *u = strchr(req, ' ');
    if (!u) { fail(c, 0, 400, "Bad Request"); return; }
    *u++ = 0;
    char *sp = strchr(u, ' ');
    char *ver = "HTTP/1.0";
    if (sp) { *sp = 0; ver = sp + 1; ver[strcspn(ver, "\r\n")] = 0; }
    u[strcspn(u, " \r\n")] = 0;
    int head = !strcmp(m, "HEAD");
    method = head ? "HEAD" : m;
    target = u;
    /* strchr cannot see past the NULs the request-line split wrote */
    char *headers = memchr(req, '\n', hend - req);
    headers = headers ? headers + 1 : hend;
    int hw = hend[0] == '\r' ? 4 : 2;
    long blen = n - (hend + hw - req);
    char *body = hend + hw;

    int f = froute(u);
    if (f < 0 && strcmp(m, "GET") && !head) { fail(c, head, 501, "Not Implemented"); return; }
    if (f < 0 && health_on && (!strcmp(u, "/health") || !strncmp(u, "/health?", 8))) { health(c, head); return; }
    if (f < 0 && strstr(u, "..")) { fail(c, head, 403, "Forbidden"); return; }

    if (f >= 0) {
        /* FastCGI: POST/PUT/DELETE need a length; read the body, bounded */
        if (strcmp(m, "GET") && !head && strcmp(m, "POST") && strcmp(m, "PUT") &&
            strcmp(m, "DELETE")) { fail(c, head, 501, "Not Implemented"); return; }
        char vbuf[64];
        char *cl = headerget(headers, hend, "Content-Length", vbuf, sizeof vbuf);
        int bodied = !strcmp(m, "POST") || !strcmp(m, "PUT") || !strcmp(m, "DELETE");
        if (bodied && !cl) { fail(c, head, 411, "Length Required"); return; }
        long want = cl ? atol(cl) : 0;
        if (want < 0) { fail(c, head, 400, "Bad Request"); return; }
        if (max_body && want > max_body) { fail(c, head, 413, "Payload Too Large"); return; }
        long got = want < blen ? want : blen;
        fcgi_serve(c, f, u, ver, headers, hend, body, got, want);
        return;
    }
    char *q = strchr(u, '?');
    if (q) *q = 0;
    char path[512];
    snprintf(path, sizeof path, ".%s", u);
    struct stat st;
    /* a link may point anywhere; what it leads to outside DIR is not served */
    if (stat(path, &st) < 0 || !inside(path)) {
        char *msg = "404 Not Found\n";
        reply(c, 404, "Not Found", "text/plain", strlen(msg));
        if (!head) writeall(c, msg, strlen(msg));
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        char idx[600];
        snprintf(idx, sizeof idx, "%s/%s", path, index_name);
        if (stat(idx, &st) == 0 && inside(idx)) strcpy(path, idx);
        else if (!listing) { fail(c, head, 403, "Forbidden"); return; }
        else {
            DIR *d = opendir(path);
            struct dirent *de;
            reply(c, 200, "OK", "text/html", -1);
            if (head || !d) return;
            n = snprintf(line, sizeof line, "<html><body><h1>Index of %s</h1><ul>\n", u);
            writeall(c, line, n);
            while ((de = readdir(d))) {
                if (de->d_name[0] == '.') continue;
                n = snprintf(line, sizeof line, "<li><a href=\"%s%s%s\">%s</a></li>\n", u,
                             u[strlen(u) - 1] == '/' ? "" : "/", de->d_name, de->d_name);
                writeall(c, line, n);
            }
            closedir(d);
            writeall(c, "</ul></body></html>\n", 20);
            return;
        }
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) { reply(c, 403, "Forbidden", "text/plain", 0); return; }
    char buf[2048];
    while (!tbenc && (k = read(fd, buf, sizeof buf)) > 0)     /* bytes, or trytes? */
        for (long i = 0; i < k; i++) if (buf[i] < 0 || buf[i] > 255) { tbenc = 1; break; }
    lseek(fd, 0, SEEK_SET);
    reply(c, 200, "OK", mime(path), tbenc ? -1 : st.st_size);
    if (!head && tbenc) {
        FILE *f2 = fdopen(fd, "rb");
        struct tbstate ts;
        unsigned char b[2187];
        memset(&ts, 0, sizeof ts);
        while (f2 && (k = tb_read(f2, b, sizeof b, &ts)) > 0) if (writeall(c, (char *)b, k) < 0) break;
        if (f2) fclose(f2);
        return;
    }
    if (!head)
        while ((k = read(fd, buf, sizeof buf)) > 0) if (writeall(c, buf, k) < 0) break;
    close(fd);
}

static char *dir, *user;

/* a size: digits and K, M or G (1024s); -1 when it is not one */
static long size_arg(char *v)
{
    char *e;
    long n = strtol(v, &e, 10);
    if (e == v || n < 0) return -1;
    if (*e == 'K' || *e == 'k') n *= 1024, e++;
    else if (*e == 'M' || *e == 'm') n *= 1024L * 1024, e++;
    else if (*e == 'G' || *e == 'g') n *= 1024L * 1024 * 1024, e++;
    return *e ? -1 : n;
}

static int yesno(char *v) { return !strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "1") ? 1 :
                                   !strcmp(v, "no") || !strcmp(v, "off") || !strcmp(v, "0") ? 0 : -1; }

static int add_route(char *prefix, char *addr)
{
    if (nfcgi >= MAXF || !*prefix || !*addr) return -1;
    fprefix[nfcgi] = strdup(prefix);
    faddr[nfcgi] = strdup(addr);
    nfcgi++;
    return 0;
}

/* httpd.conf(5): "KEY VALUE" lines, # comments; 0, else 2 after saying
 * which line is wrong. A missing file is fine unless it was named. */
static int load_conf(char *path, int named)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        if (!named) return 0;
        fprintf(stderr, "httpd: %s: %s\n", path, strerror(errno));
        return 2;
    }
    char line[1024];
    for (int ln = 1; fgets(line, sizeof line, f); ln++) {
        char *k = line, *v, *v2, *end;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        while (*k == ' ' || *k == '\t') k++;
        for (end = k + strlen(k); end > k && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'); ) *--end = 0;
        if (!*k) continue;
        for (v = k; *v && *v != ' ' && *v != '\t'; v++) ;
        if (*v) *v++ = 0;
        while (*v == ' ' || *v == '\t') v++;
        int bad = !*v;
        if (bad) ;
        else if (!strcmp(k, "port")) bad = (port = atoi(v)) <= 0 || port > 65535;
        else if (!strcmp(k, "root")) dir = strdup(v);
        else if (!strcmp(k, "user")) user = strdup(v);
        else if (!strcmp(k, "timeout")) bad = atoi(v) <= 0 || !(fcgi_secs = (unsigned)atoi(v));
        else if (!strcmp(k, "max_body")) bad = (max_body = size_arg(v)) < 0;
        else if (!strcmp(k, "index")) index_name = strdup(v);
        else if (!strcmp(k, "listing")) bad = (listing = yesno(v)) < 0;
        else if (!strcmp(k, "health")) bad = (health_on = yesno(v)) < 0;
        else if (!strcmp(k, "fastcgi")) {
            for (v2 = v; *v2 && *v2 != ' ' && *v2 != '\t'; v2++) ;
            if (*v2) *v2++ = 0;
            while (*v2 == ' ' || *v2 == '\t') v2++;
            bad = add_route(v, v2) < 0;
        } else {
            fprintf(stderr, "httpd: %s:%d: unknown setting %s\n", path, ln, k);
            fclose(f);
            return 2;
        }
        if (bad) {
            fprintf(stderr, "httpd: %s:%d: a bad value for %s\n", path, ln, k);
            fclose(f);
            return 2;
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    /* the file first (-f FILE, else /etc/httpd.conf when it is there),
     * then the flags, which win */
    char *conf = access(CONF, F_OK) == 0 ? CONF : BASECONF;
    int named = 0;
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "-f")) { conf = argv[i + 1]; named = 1; }
    int r = load_conf(conf, named);
    if (r) return r;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-f") && i + 1 < argc) i++;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) user = argv[++i];
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) fcgi_secs = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) {
            if ((max_body = size_arg(argv[++i])) < 0) { fprintf(stderr, "httpd: -b wants a size (64M, 512K, 0)\n"); return 2; }
        }
        else if (!strcmp(argv[i], "-F") && i + 1 < argc) {
            char *a = argv[++i], *eq = strchr(a, '=');
            if (!eq || eq == a || !eq[1]) { fprintf(stderr, "httpd: -F wants PREFIX=ADDR\n"); return 2; }
            *eq = 0;
            if (add_route(a, eq + 1) < 0) { fprintf(stderr, "httpd: at most %d FastCGI routes\n", MAXF); return 2; }
        }
        else { fprintf(stderr, "usage: httpd [-f FILE] [-p PORT] [-d DIR] [-u USER] [-F PREFIX=ADDR]... [-t SECS] [-b SIZE]\n"); return 2; }
    }
    struct passwd *pw = 0;
    if (user && !(pw = getpwnam(user))) { fprintf(stderr, "httpd: no user %s\n", user); return 1; }
    if (!dir) dir = access("/var/www", R_OK) == 0 ? "/var/www" : ".";
    if (chdir(dir) < 0 || !realpath(".", root)) { perror(dir); return 1; }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 8) < 0) {
        perror("httpd");
        return 1;
    }
    /* the port is ours: from here on, the user's rights only (the
     * groups first, while we may still change them) */
    if (pw && (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 || setuid(pw->pw_uid) < 0)) {
        perror("httpd: dropping to the user");
        return 1;
    }
    if (pw && (setuid(0) == 0 || getuid() != pw->pw_uid)) {
        fprintf(stderr, "httpd: still privileged after setuid\n");
        return 1;
    }
    openlog("httpd", LOG_PID, LOG_DAEMON);
    struct sigaction al;
    memset(&al, 0, sizeof al);
    al.sa_handler = onalarm;
    sigaction(SIGALRM, &al, 0);
    signal(SIGCHLD, SIG_IGN);
    if (pw) syslog(LOG_NOTICE, "serving %s on port %d as %s", dir, port, pw->pw_name);
    else syslog(LOG_NOTICE, "serving %s on port %d", dir, port);
    for (;;) {
        struct sockaddr_in peer;
        socklen_t len = sizeof peer;
        int c = accept(s, (struct sockaddr *)&peer, &len);
        if (c < 0) continue;
        int pid = fork();
        if (pid == 0) {
            close(s);
            timedout = 0;
            if (!inet_ntop(AF_INET, &peer.sin_addr, peer_ip, sizeof peer_ip))
                strcpy(peer_ip, "-");
            peer_port = ntohs(peer.sin_port);
            serve(c);
            close(c);
            _exit(0);
        }
        if (pid < 0) syslog(LOG_ERR, "fork: %s", strerror(errno));
        close(c);
        while (waitpid(-1, 0, WNOHANG) > 0) ;
    }
}
