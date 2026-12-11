/* tests/httpd/app.c - the small FastCGI responder the httpd suite puts
 * behind httpd's -F /app (the Tryton framework itself is covered by
 * tests/ty/webfw.ty and by sysweb). It listens on
 * unix:/tmp/testapp.sock, reads one request per connection, and
 * answers a CGI head and body; the routes are the cases the suite
 * checks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>

/* read exactly n; -1 at EOF */
static int readn(int s, char *b, long n)
{
    while (n > 0) {
        long k = read(s, b, n);
        if (k <= 0) return -1;
        b += k;
        n -= k;
    }
    return 0;
}

static char *params;          /* the PARAMS bytes of the request */
static long plen;

/* a name-value length at *ip: one byte under 128, four (high bit
 * set) over; -1 on a truncated one */
static long rdlen(long *ip)
{
    if (*ip >= plen) return -1;
    long n = params[*ip] & 255;
    (*ip)++;
    if (!(n & 0x80)) return n;
    if (*ip + 3 > plen) return -1;
    n = ((n & 0x7f) << 24) | ((params[*ip] & 255) << 16) |
        ((params[*ip + 1] & 255) << 8) | (params[*ip + 2] & 255);
    *ip += 3;
    return n;
}

static void param(char *name, char *val, long vsz)   /* the value of NAME, or "" */
{
    val[0] = 0;
    long nl = strlen(name);
    for (long i = 0; i < plen; ) {
        long n2 = rdlen(&i), v2 = rdlen(&i);
        if (n2 < 0 || v2 < 0 || i + n2 + v2 > plen) return;
        if (n2 == nl && !memcmp(params + i, name, nl)) {
            long n = v2 < vsz - 1 ? v2 : vsz - 1;
            memcpy(val, params + i + n2, n);
            val[n] = 0;
            return;
        }
        i += n2 + v2;
    }
}

static long tot;               /* bytes written this reply */
static int werr;               /* errno of the write that failed */

static int writen(int s, char *b, long n)
{
    while (n > 0) {
        long k = write(s, b, n);
        if (k <= 0) { werr = errno; return -1; }
        tot += k;
        b += k;
        n -= k;
    }
    return 0;
}

static void rec(int s, int type, int rid, char *content, long len)
{
    char h[8];
    h[0] = 1; h[1] = (char)type;
    h[2] = (char)((rid >> 8) & 255); h[3] = (char)(rid & 255);   /* masked: a trivm char is a tryte */
    h[4] = (char)((len >> 8) & 255); h[5] = (char)(len & 255);
    h[6] = 0; h[7] = 0;
    if (writen(s, h, 8) < 0) return;
    if (len) writen(s, content, len);
}

/* STDOUT in records of at most 65535, the empty one last, END_REQUEST */
static void reply(int s, int rid, char *out, long n)
{
    tot = 0;
    werr = 0;
    for (long off = 0; ; ) {
        long k = n - off > 65535 ? 65535 : n - off;
        rec(s, 6, rid, out + off, k);
        off += k;
        if (k == 0) break;
    }
    rec(s, 3, rid, "\0\0\0\0\0\0\0", 8);
    FILE *f = fopen("/tmp/applog", "a");
    if (f) { fprintf(f, "reply wanted %ld wrote %ld err %d\n", n, tot, werr); fclose(f); }
}

static void answer(int s, int rid)
{
    char out[262144], m[16], pi[256], q[512], sid[256];
    param("REQUEST_METHOD", m, sizeof m);
    param("PATH_INFO", pi, sizeof pi);
    param("QUERY_STRING", q, sizeof q);
    param("HTTP_COOKIE", sid, sizeof sid);
    int n = snprintf(out, sizeof out,
                     "Status: 200 OK\r\nContent-Type: text/plain\r\n\r\n"
                     "method=%s path=%s q=%s sid=%s\n", m, pi, q, sid);
    reply(s, rid, out, n);
}

int main(void)
{
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    un.sun_family = AF_UNIX;
    strcpy(un.sun_path, "/tmp/testapp.sock");
    unlink(un.sun_path);
    signal(SIGPIPE, SIG_IGN);          /* a client may leave mid-reply */
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0 || bind(srv, (struct sockaddr *)&un, sizeof un) < 0 || listen(srv, 8) < 0) {
        perror("testapp");
        return 1;
    }
    for (;;) {
        int c = accept(srv, 0, 0);
        if (c < 0) continue;
        plen = 0;
        char rh[8], body[65536];
        int done = 0, rid = 1;
        long blen = 0, btotal = 0;        /* btotal: all of the body, kept or not */
        while (!done) {
            if (readn(c, rh, 8) < 0) { done = -1; break; }
            long clen = ((rh[4] & 255) << 8) | (rh[5] & 255);
            long pad = rh[6] & 255;
            char *content = malloc(clen ? clen : 1);
            if (!content || readn(c, content, clen) < 0) { free(content); done = -1; break; }
            for (long z = 0; z < pad; z++) { char t; if (readn(c, &t, 1) < 0) { free(content); done = -1; break; } }
            if (done == -1) { free(content); break; }
            if (rh[1] == 4) {                 /* PARAMS */
                if (clen) {
                    params = realloc(params, plen + clen);
                    memcpy(params + plen, content, clen);
                    plen += clen;
                }
            } else if (rh[1] == 5) {          /* STDIN */
                btotal += clen;
                if (clen == 0) done = 1;
                else if (blen + clen <= (long)sizeof body) {
                    memcpy(body + blen, content, clen);
                    blen += clen;
                }
            }
            free(content);
        }
        if (done == -1) { close(c); continue; }
        char pi[256];
        param("PATH_INFO", pi, sizeof pi);
        char *path = pi;
        if (!strcmp(path, "/len")) {         /* an upload: how much arrived */
            char out[128];
            int n = snprintf(out, sizeof out, "Status: 200 OK\r\nContent-Type: text/plain\r\n\r\nlen=%ld\n", btotal);
            reply(c, rid, out, n);
        } else if (!strcmp(path, "/echo")) {
            answer(c, rid);
        } else if (!strcmp(path, "/form")) {
            char *out = malloc(blen + 128);
            int n = snprintf(out, blen + 128, "Status: 200 OK\r\nContent-Type: text/plain\r\n\r\nbody=%.*s\n",
                             (int)blen, body);
            reply(c, rid, out, n);
            free(out);
        } else if (!strcmp(path, "/redir")) {
            char *out = "Status: 303 See Other\r\nLocation: /app/echo\r\n\r\n";
            reply(c, rid, out, strlen(out));
        } else if (!strcmp(path, "/miss")) {
            char *out = "Status: 404 Not Found\r\nContent-Type: text/plain\r\n\r\napp says no\n";
            reply(c, rid, out, strlen(out));
        } else if (!strcmp(path, "/big")) {
            char *out = malloc(70100);
            int n = snprintf(out, 70100, "Content-Type: text/plain\r\n\r\n");
            memset(out + n, 'z', 70000);
            reply(c, rid, out, n + 70000);
            free(out);
        } else if (!strcmp(path, "/slow")) {
            sleep(10);
            char *out = "Content-Type: text/plain\r\n\r\nslow done\n";
            reply(c, rid, out, strlen(out));
        } else {
            char *out = "Status: 404 Not Found\r\n\r\nno such route\n";
            reply(c, rid, out, strlen(out));
        }
        close(c);
    }
}
