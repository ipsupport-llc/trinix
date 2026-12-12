/* FastCGI request and response framing over a nonblocking socket. */
#include "httpd.h"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <syslog.h>
#include <unistd.h>

#define APPMAX 16384
#define PARAMMAX 65535

struct app {
    struct watch watch;
    int fd, uploading, sent, type, no_body;
    long due, body, left, pad, header_n, response_left, err_n;
    char header[8], err[512];
    char *tx, *head;
    long tx_off, tx_len, head_n;
};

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

static char par[PARAMMAX];

static char *putparam(char *p, char *name, char *value)
{
    if (!p) return 0;
    long nn = strlen(name), nv = strlen(value);
    long size = nn + nv + (nn < 128 ? 1 : 4) + (nv < 128 ? 1 : 4);
    if (size > par + sizeof par - p) return 0;
    putlen(&p, nn);
    putlen(&p, nv);
    memcpy(p, name, nn);
    memcpy(p + nn, value, nv);
    return p + nn + nv;
}

static long params(struct conn *c, char *prefix, char *method, char *u, char *ver,
                   char *headers, char *hend, long blen)
{
    /* CGI/1.1 parameters, then every request header as HTTP_NAME */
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
    p = putparam(p, "REMOTE_ADDR", c->peer_ip);
    snprintf(vbuf, sizeof vbuf, "%d", c->peer_port);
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
    return p ? p - par : -1;

}

/* Resolve configured hosts before entering the event loop. */
void resolve_route(struct route *r)
{
    char *addr = r->addr;
    memset(&r->sa, 0, sizeof r->sa);
    if (!strncmp(addr, "unix:", 5)) {
        if (strlen(addr + 5) >= sizeof r->sa.un.sun_path) return;
        r->sa.un.sun_family = r->family = AF_UNIX;
        strcpy(r->sa.un.sun_path, addr + 5);
        r->salen = sizeof r->sa.un;
        return;
    }
    char *colon = strrchr(addr, ':');
    char host[256];
    if (!colon || colon - addr >= (long)sizeof host) return;
    memcpy(host, addr, colon - addr);
    host[colon - addr] = 0;
    long p = decimal(colon + 1, strlen(colon + 1));
    if (p <= 0 || p > 65535) return;
    struct hostent *h = gethostbyname(host);
    if (!h || !h->h_addr_list[0]) return;
    r->sa.in.sin_family = r->family = AF_INET;
    r->sa.in.sin_port = htons((in_port_t)p);
    memcpy(&r->sa.in.sin_addr, h->h_addr_list[0], sizeof r->sa.in.sin_addr);
    r->salen = sizeof r->sa.in;
}

static void record(char *h, int type, long n)
{
    h[0] = 1;
    h[1] = (char)type;
    h[2] = 0;
    h[3] = 1;
    h[4] = (char)((n >> 8) & 255);
    h[5] = (char)(n & 255);
    h[6] = h[7] = 0;
}

static void app_timer(struct app *a)
{
    a->due = fcgi_secs ? now_ms() + (long)fcgi_secs * 1000 : LONG_MAX;
}

void fcgi_close(struct conn *c)
{
    struct app *a = c->app;
    if (!a) return;
    event_remove(&a->watch);
    close(a->fd);
    free(a->tx);
    free(a->head);
    if (a->err_n) {
        a->err[a->err_n] = 0;
        syslog(LOG_ERR, "fcgi: %s", a->err);
    }
    free(a);
    c->app = 0;
}

void fcgi_start(struct conn *c, struct route *r, char *method, char *url, char *ver,
                char *headers, char *hend, long body)
{
    long n = params(c, r->prefix, method, url, ver, headers, hend, body);
    if (n < 0) { fail(c, 400, "Bad Request"); return; }
    int fd = r->salen ? stream_socket(r->family) : -1;
    if (fd < 0) { fail(c, 502, "Bad Gateway"); return; }
    if (connect(fd, (struct sockaddr *)&r->sa, r->salen) < 0 && errno != EINPROGRESS) {
        close(fd);
        fail(c, 502, "Bad Gateway");
        return;
    }
    struct app *a = calloc(1, sizeof *a);
    if (a) a->tx = malloc(n + 32);
    if (!a || !a->tx || event_add(&a->watch, fd, EV_WRITE) < 0) {
        if (a) free(a->tx);
        free(a);
        close(fd);
        fail(c, 502, "Bad Gateway");
        return;
    }
    a->fd = fd;
    a->uploading = 1;
    a->body = body;
    a->response_left = -1;
    record(a->tx, 1, 8);
    memcpy(a->tx + 8, "\0\1\0\0\0\0\0", 8);
    record(a->tx + 16, 4, n);
    memcpy(a->tx + 24, par, n);
    record(a->tx + 24 + n, 4, 0);
    a->tx_len = n + 32;
    c->app = a;
    app_timer(a);
}

int fcgi_client_interest(struct conn *c)
{
    struct app *a = c->app;
    return a && a->uploading && a->body && !a->tx ? EV_READ : 0;
}

static void app_fail(struct conn *c, int code, char *what)
{
    int sent = c->app->sent;
    fcgi_close(c);
    if (sent) {
        c->keep = 0;
        c->finished = 1;
    } else fail(c, code, what);
}

static void body_piece(struct conn *c, int readable)
{
    struct app *a = c->app;
    long want = a->body < PIECE ? a->body : PIECE;
    if (want && !c->in_len && !readable) return;
    char *b = malloc(want + 8);
    if (!b) { app_fail(c, 502, "Bad Gateway"); return; }
    long n = want;
    if (want && c->in_len) {
        if (n > c->in_len) n = c->in_len;
        memcpy(b + 8, c->in, n);
        consume_input(c, n);
    } else if (want) {
        n = read(c->fd, b + 8, want);
        if (n <= 0) {
            free(b);
            if (!n || !retry_io()) app_fail(c, 400, "Bad Request");
            return;
        }
    }
    record(b, 5, n);
    a->tx = b;
    a->tx_len = n + 8;
    a->body -= n;
    app_timer(a);
}

void fcgi_client_step(struct conn *c)
{
    if (fcgi_client_interest(c)) body_piece(c, 1);
}

long fcgi_deadline(struct conn *c)
{
    return c->app->due;
}

static int header_is(char *l, char *colon, char *name)
{
    return colon && colon - l == (long)strlen(name) && !strncasecmp(l, name, colon - l);
}

static int response_head(struct conn *c, char *start, char *end)
{
    struct app *a = c->app;
    int code = 200, location = 0;
    long len;
    char *value = headerval(start, end, "Status", &len);
    if (value) {
        if (len < 3) return -1;
        code = decimal(value, 3);
        if (code < 200 || code > 599) return -1;
    }
    location = headerval(start, end, "Location", &len) != 0;
    if (code == 200 && location) code = 302;
    value = headerval(start, end, "Content-Length", &len);
    if (value) {
        a->response_left = decimal(value, len);
        if (a->response_left < 0) return -1;
    }
    a->no_body = c->head || code == 204 || code == 304 || code == 205;
    c->chunked = c->keep && a->response_left < 0 && !a->no_body;
    a->sent = 1;
    request_log(c, code);
    char h[128];
    int n = snprintf(h, sizeof h, "%s %d %s\r\nServer: trinix-httpd\r\n",
                     c->http11 ? "HTTP/1.1" : "HTTP/1.0", code, reason(code));
    queue(c, h, n);
    int length_sent = 0;
    for (char *l = start; l < end; ) {
        char *le = memchr(l, '\n', end - l);
        if (!le) le = end;
        char *e = le;
        if (e > l && e[-1] == '\r') e--;
        char *colon = memchr(l, ':', e - l);
        if (header_is(l, colon, "Content-Length")) {
            if (!length_sent && code != 204 && code != 205) {
                n = snprintf(h, sizeof h, "Content-Length: %ld\r\n", a->response_left);
                queue(c, h, n);
            }
            length_sent = 1;
        } else if (colon && colon > l && !header_is(l, colon, "Status") &&
                   !header_is(l, colon, "Connection") && !header_is(l, colon, "Transfer-Encoding")) {
            queue(c, l, e - l);
            queue(c, "\r\n", 2);
        }
        l = le + 1;
    }
    if (code == 205) queue(c, "Content-Length: 0\r\n", 19);
    if (c->chunked) queue(c, "Transfer-Encoding: chunked\r\n", 28);
    if (!c->keep) queue(c, "Connection: close\r\n", 19);
    queue(c, "\r\n", 2);
    return 0;
}

static void stdout_body(struct conn *c, char *buf, long n)
{
    struct app *a = c->app;
    if (a->no_body) return;
    if (a->response_left >= 0) {
        if (n > a->response_left) {
            n = a->response_left;
            c->keep = 0;
        }
        a->response_left -= n;
    }
    payload(c, buf, n);
}

static int response_data(struct conn *c, char *buf, long n)
{
    struct app *a = c->app;
    if (a->sent) { stdout_body(c, buf, n); return 0; }
    if (!a->head && !(a->head = malloc(APPMAX + 1))) return -1;
    long prev = a->head_n;
    long take = n < APPMAX - prev ? n : APPMAX - prev;
    memcpy(a->head + prev, buf, take);
    a->head_n += take;
    a->head[a->head_n] = 0;
    for (long i = prev > 3 ? prev - 3 : 0; i + 1 < a->head_n; i++) {
        char *p = a->head + i;
        int sep = 0;
        if (p[0] == '\n' && p[1] == '\n') sep = 2;
        else if (i + 3 < a->head_n && !memcmp(p, "\r\n\r\n", 4)) sep = 4;
        if (!sep) continue;
        if (memchr(a->head, 0, i) || response_head(c, a->head, p) < 0) return -1;
        stdout_body(c, p + sep, a->head_n - i - sep);
        stdout_body(c, buf + take, n - take);
        free(a->head);
        a->head = 0;
        return 0;
    }
    return a->head_n == APPMAX ? -1 : 0;
}

static void stderr_data(struct app *a, char *buf, long n)
{
    for (long i = 0; i < n; i++) {
        if (buf[i] != '\n' && a->err_n + 1 < (long)sizeof a->err) {
            a->err[a->err_n++] = buf[i];
            continue;
        }
        a->err[a->err_n] = 0;
        syslog(LOG_ERR, "fcgi: %s", a->err);
        a->err_n = 0;
        if (buf[i] != '\n') a->err[a->err_n++] = buf[i];
    }
}

static void read_app(struct conn *c)
{
    struct app *a = c->app;
    char buf[PIECE];
    long want = a->left ? a->left : a->pad;
    if (want > PIECE) want = PIECE;
    long n;
    if (!want) n = read(a->fd, a->header + a->header_n, 8 - a->header_n);
    else n = read(a->fd, buf, want);
    if (n <= 0) {
        if (!n || !retry_io()) app_fail(c, 502, "Bad Gateway");
        return;
    }
    if (!want) {
        a->header_n += n;
        if (a->header_n != 8) return;
        a->header_n = 0;
        if (a->header[0] != 1 || a->header[2] != 0 || a->header[3] != 1) {
            app_fail(c, 502, "Bad Gateway");
            return;
        }
        a->type = a->header[1];
        a->left = (a->header[4] & 255) * 256 + (a->header[5] & 255);
        a->pad = a->header[6] & 255;
    } else if (a->left) {
        a->left -= n;
        if (a->type == 6 && response_data(c, buf, n) < 0) {
            app_fail(c, 502, "Bad Gateway");
            return;
        }
        if (a->type == 7) stderr_data(a, buf, n);
    } else a->pad -= n;
    if (!a->left && !a->pad && a->type == 3) {
        if (!a->sent || (!a->no_body && a->response_left > 0)) {
            app_fail(c, 502, "Bad Gateway");
            return;
        }
        fcgi_close(c);
        finish_reply(c);
    }
}

static void write_app(struct conn *c)
{
    struct app *a = c->app;
    long want = a->tx_len - a->tx_off;
    if (want > PIECE) want = PIECE;
    long n = write(a->fd, a->tx + a->tx_off, want);
    if (n <= 0) {
        if (!n || !retry_io()) app_fail(c, 502, "Bad Gateway");
        return;
    }
    a->tx_off += n;
    app_timer(a);
    if (a->tx_off < a->tx_len) return;
    if (a->tx[1] == 5 && a->tx_len == 8) a->uploading = 0;
    free(a->tx);
    a->tx = 0;
    a->tx_off = a->tx_len = 0;
}

void fcgi_step(struct conn *c, long now)
{
    struct app *a = c->app;
    int ready = a->watch.ready;
    if (now >= a->due) { app_fail(c, 504, "Gateway Timeout"); return; }
    if (a->uploading) {
        if (ready & EV_END) { app_fail(c, 502, "Bad Gateway"); return; }
        if (a->tx && (ready & EV_WRITE)) write_app(c);
        if (c->app && a->uploading && !a->tx) body_piece(c, 0);
    } else if (!c->out_len && (ready & (EV_READ | EV_END))) read_app(c);
    if (!c->app) return;
    int interest = 0;
    if (a->tx) interest = EV_WRITE;
    else if (!a->uploading && !c->out_len) interest = EV_READ;
    event_modify(&a->watch, interest);
}
