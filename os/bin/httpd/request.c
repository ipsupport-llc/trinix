/* Parse the request head and retain bytes read for the body or next request. */
#include "httpd.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <syslog.h>
#include <unistd.h>

/* the trimmed value of header NAME in [h, hend), or 0 if absent */
char *headerval(char *h, char *hend, char *name, long *len)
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
            *len = e - v;
            return v;
        }
        l = le + 1;
    }
    return 0;
}

long decimal(char *s, long n)
{
    long v = 0;
    if (!n) return -1;
    for (long i = 0; i < n; i++) {
        int d = s[i] - '0';
        if (d < 0 || d > 9 || v > (LONG_MAX - d) / 10) return -1;
        v = v * 10 + d;
    }
    return v;
}

static int wants_close(char *p, long n)
{
    while (n > 0) {
        while (n && (*p == ' ' || *p == '\t' || *p == ',')) { p++; n--; }
        long k = 0;
        while (k < n && p[k] != ',') k++;
        long len = k;
        while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
        if (len == 5 && !strncasecmp(p, "close", 5)) return 1;
        p += k;
        n -= k;
    }
    return 0;
}

static long request_length(struct conn *c, char *headers, char *end)
{
    long body = -1;
    for (char *l = headers; l < end; ) {
        char *le = memchr(l, '\n', end - l);
        if (!le) le = end;
        char *colon = memchr(l, ':', le - l);
        if (!colon) return -2;
        long n = colon - l, len = le - colon - 1;
        char *v = colon + 1;
        while (len && (*v == ' ' || *v == '\t')) { v++; len--; }
        while (len && strchr(" \t\r", v[len - 1])) len--;
        if (n == 14 && !strncasecmp(l, "Content-Length", n)) {
            if (body >= 0 || (body = decimal(v, len)) < 0) return -2;
        } else if (n == 17 && !strncasecmp(l, "Transfer-Encoding", n)) return -2;
        else if (n == 10 && !strncasecmp(l, "Connection", n) && wants_close(v, len))
            c->keep = 0;
        l = le + 1;
    }
    return body;
}

static void dispatch(struct conn *c, char *hend, long used)
{
    char *m = c->in;
    char *line = memchr(m, '\n', hend - m);
    char *headers = line ? line + 1 : hend;
    char *e = line ? line : hend;
    if (e > m && e[-1] == '\r') e--;
    char *u = memchr(m, ' ', e - m);
    c->active = 1;
    if (!u || memchr(m, 0, used)) { fail(c, 400, "Bad Request"); return; }
    *e = 0;
    *u++ = 0;
    char *ver = strchr(u, ' ');
    if (ver) *ver++ = 0;
    else ver = "HTTP/1.0";
    if (*u != '/') { fail(c, 400, "Bad Request"); return; }
    c->http11 = c->keep = !strcmp(ver, "HTTP/1.1");
    c->head = !strcmp(m, "HEAD");
    char logline[31 + 1 + 240 + 1];
    int pathlen = strcspn(u, "?");
    if (pathlen > 240) pathlen = 240;
    snprintf(logline, sizeof logline, "%.31s %.*s", m, pathlen, u);
    c->log_request = strdup(logline);
    long body = request_length(c, headers, hend);
    struct site *site = request_site(headers, hend);
    struct route *r = froute(site, u);
    int bodied = !strcmp(m, "POST") || !strcmp(m, "PUT") || !strcmp(m, "DELETE");
    if (body == -2) fail(c, 400, "Bad Request");
    else if (strcmp(m, "GET") && !c->head && !(r && bodied))
        fail(c, 501, "Not Implemented");
    else if (r && bodied && body < 0) fail(c, 411, "Length Required");
    else if (r && max_body && body > max_body) fail(c, 413, "Payload Too Large");
    else if (r) fcgi_start(c, r, m, u, ver, headers, hend, body > 0 ? body : 0);
    else if (body > 0) fail(c, 400, "Bad Request");
    else static_start(c, site, u);
    consume_input(c, used);
}

static int parse_head(struct conn *c, long from)
{
    for (long i = from; i + 1 < c->in_len; i++) {
        if (c->in[i] == '\n' && c->in[i + 1] == '\n') {
            dispatch(c, c->in + i, i + 2);
            return 1;
        }
        if (c->in[i] == '\r' && i + 3 < c->in_len &&
            !memcmp(c->in + i, "\r\n\r\n", 4)) {
            dispatch(c, c->in + i, i + 4);
            return 1;
        }
    }
    if (c->in_len >= HEADMAX) {
        fail(c, 400, "Bad Request");
        return 1;
    }
    return 0;
}

void read_request(struct conn *c, int ready)
{
    if (!ready) { parse_head(c, 0); return; }
    if (c->in_cap == c->in_len) {
        long cap = c->in_cap ? c->in_cap * 2 : 1024;
        char *buf = realloc(c->in, cap);
        if (!buf) { c->dead = 1; return; }
        c->in = buf;
        c->in_cap = cap;
    }
    long n = read(c->fd, c->in + c->in_len, c->in_cap - c->in_len);
    if (n > 0) {
        c->deadline = now_ms() + keepalive_secs * 1000;
        long from = c->in_len > 3 ? c->in_len - 3 : 0;
        c->in_len += n;
        parse_head(c, from);
    } else if (!n && c->in_len) fail(c, 400, "Bad Request");
    else if (!n || !retry_io()) c->dead = 1;
}

void request_log(struct conn *c, int code)
{
    syslog(code >= 500 ? LOG_ERR : LOG_INFO, "%s %s %d",
           c->peer_ip, c->log_request ? c->log_request : "- -", code);
}

void queue(struct conn *c, const char *data, long n)
{
    if (c->dead || !n) return;
    if (c->out_len + n > c->out_cap) {
        long cap = c->out_cap ? c->out_cap * 2 : 512;
        if (cap < c->out_len + n) cap = c->out_len + n;
        char *buf = realloc(c->out, cap);
        if (!buf) { c->dead = 1; return; }
        c->out = buf;
        c->out_cap = cap;
    }
    if (!c->out_len) c->deadline = now_ms() + keepalive_secs * 1000;
    memcpy(c->out + c->out_len, data, n);
    c->out_len += n;
}

void payload(struct conn *c, const char *data, long n)
{
    if (c->head || !n) return;
    if (c->chunked) {
        char h[32];
        int len = snprintf(h, sizeof h, "%lx\r\n", (unsigned long)n);
        queue(c, h, len);
    }
    queue(c, data, n);
    if (c->chunked) queue(c, "\r\n", 2);
}

void finish_reply(struct conn *c)
{
    if (c->chunked && !c->head) queue(c, "0\r\n\r\n", 5);
    c->finished = 1;
}

void reply(struct conn *c, int code, char *what, char *type, long len, int encoded)
{
    request_log(c, code);
    c->chunked = c->keep && len < 0;
    char h[512];
    int n = snprintf(h, sizeof h, "%s %d %s\r\nServer: trinix-httpd\r\nContent-Type: %s\r\n",
                     c->http11 ? "HTTP/1.1" : "HTTP/1.0", code, what, type);
    if (encoded) n += snprintf(h + n, sizeof h - n, "Content-Encoding: x-tbytes\r\n");
    if (len >= 0) n += snprintf(h + n, sizeof h - n, "Content-Length: %ld\r\n", len);
    if (c->chunked) n += snprintf(h + n, sizeof h - n, "Transfer-Encoding: chunked\r\n");
    if (!c->keep) n += snprintf(h + n, sizeof h - n, "Connection: close\r\n");
    queue(c, h, n);
    queue(c, "\r\n", 2);
}

void error_reply(struct conn *c, int code, char *what)
{
    c->active = 1;
    char msg[64];
    int n = snprintf(msg, sizeof msg, "%d %s\n", code, what);
    reply(c, code, what, "text/plain", n, 0);
    payload(c, msg, n);
    finish_reply(c);
}

void fail(struct conn *c, int code, char *what)
{
    c->keep = 0;
    error_reply(c, code, what);
}
