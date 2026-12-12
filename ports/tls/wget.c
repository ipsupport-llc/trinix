/* wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL - fetch an http:// or https:// URL with
 * HTTP/1.0 into FILE (the last part of the path, index.html, or - for
 * stdout).
 *
 * https is TLS 1.3 (this port, TRINIX.md): the server's certificate is
 * checked for the host's name against /etc/ssl/certs/ca-certificates.crt
 * (--ca-certificate=FILE: against the certificates in FILE instead); -k
 * fetches without the check. It lives in the TLS port because it links
 * libtls.a. Redirects (301, 302, 303, 307, 308) are
 * followed, up to 5, also from http to https.
 *
 * Bytes arrive one per char, as tfs putb stores them; a body marked
 * "Content-Encoding: x-tbytes" (trinix's httpd sends files of trytes
 * that way) is decoded back to trytes. On a terminal a progress line
 * shows how much came, of how much, and how fast; at the end the size,
 * the time and the average speed. --tbytes decodes any body that way:
 * a file of trytes kept on a byte server (the TriLM model that
 * nn/trilm/trilm.ty offers to fetch). */
#include "tlsint.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <strings.h>
#include <tbytes.h>

#define CAFILE "/etc/ssl/certs/ca-certificates.crt"
#define MAXREDIR 5

/* a connection: a socket, and TLS on it for https */
static int sock = -1;
static struct tls *tls;
static struct tls_io io;
static struct tls_ca *ca;
static char *cafile = CAFILE;

static long rd(void *arg, unsigned char *b, long n) { return (long)recv(*(int *)arg, b, (size_t)n, 0); }
static long wr(void *arg, const unsigned char *b, long n) { return (long)send(*(int *)arg, b, (size_t)n, 0); }

static void tls_complain(char *what)
{
    struct tls_err *e = tls_error(tls);
    if (e->kind == TLS_EVERIFY)
        fprintf(stderr, "wget: the certificate is not valid: %s (code %d; -k fetches without the check)\n", e->msg, e->code);
    else fprintf(stderr, "wget: TLS %s: %s %s\n", what, e->reason, e->msg);
}

/* > 0 bytes, 0 at the end, < 0 an error (reported) */
static long cread(char *buf, long n)
{
    if (!tls) {
        long k = read(sock, buf, n);
        if (k < 0) perror("wget: read");
        return k;
    }
    long k = tls_read(tls, (unsigned char *)buf, n);
    if (k < 0 && tls_error(tls)->kind == TLS_EEOF) return 0;    /* closed without close_notify: many servers do */
    if (k < 0) tls_complain("read");
    return k;
}

static int cwrite(char *buf, long n)
{
    if (tls ? tls_write(tls, (unsigned char *)buf, n) == n : write(sock, buf, n) == n) return 0;
    if (tls) tls_complain("write");
    else perror("wget: write");
    return -1;
}

static void cclose(void)
{
    if (tls) tls_close(tls);
    if (sock >= 0) close(sock);
    tls = 0;
    sock = -1;
}

static int cconnect(char *host, int port, int https, int verify)
{
    struct hostent *h = gethostbyname(host);
    if (!h) { fprintf(stderr, "wget: %s: unknown host\n", host); return -1; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);
    memcpy(&sa.sin_addr, h->h_addr, sizeof sa.sin_addr);
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0 || connect(sock, (struct sockaddr *)&sa, sizeof sa) < 0) {
        fprintf(stderr, "wget: %s:%d: %s\n", host, port, strerror(errno));
        return -1;
    }
    if (!https) return 0;
    tls_setup();
    if (!ca) {
        ca = tls_ca_new();
        if (verify && tls_ca_load(ca, cafile) <= 0) { fprintf(stderr, "wget: no certificates in %s\n", cafile); return -1; }
    }
    io.arg = &sock;
    io.recv = rd;
    io.send = wr;
    tls = tls_new(&io, ca, host, verify);
    if (!tls) { fprintf(stderr, "wget: out of memory\n"); return -1; }
    if (tls_handshake(tls) < 0) { tls_complain("handshake"); return -1; }
    return 0;
}

/* the URL's parts; 0, or -1 for a scheme other than http and https */
static int parse(char *url, int *https, char *host, int hmax, int *port, char *path, int pmax)
{
    *https = 0;
    if (!strncmp(url, "https://", 8)) { *https = 1; url += 8; }
    else if (!strncmp(url, "http://", 7)) url += 7;
    else if (strstr(url, "://")) return -1;
    char *p = strchr(url, '/');
    int hl = p ? (int)(p - url) : (int)strlen(url);
    if (hl >= hmax) hl = hmax - 1;
    memcpy(host, url, hl);
    host[hl] = 0;
    snprintf(path, pmax, "%s", p ? p : "/");
    *port = *https ? 443 : 80;
    char *colon = strchr(host, ':');
    if (colon) { *colon = 0; *port = atoi(colon + 1); }
    return 0;
}

/* the value of header name in head (up to e), or 0; copied into v */
static char *header(char *head, char *e, char *name, char *v, int vmax)
{
    int nl = (int)strlen(name);
    for (char *l = head; l && l < e; l = strstr(l, "\r\n") ? strstr(l, "\r\n") + 2 : 0) {
        if (strncasecmp(l, name, nl) || l[nl] != ':') continue;
        char *s = l + nl + 1, *end = strstr(s, "\r\n");
        while (*s == ' ' || *s == '\t') s++;
        int n = (int)(end - s) < vmax - 1 ? (int)(end - s) : vmax - 1;
        memcpy(v, s, n);
        v[n] = 0;
        return v;
    }
    return 0;
}

int main(int argc, char **argv)
{
    char *out = 0, *arg = 0;
    int quiet = 0, verify = 1, astb = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-O") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "--tbytes")) astb = 1;
        else if (!strcmp(argv[i], "-k") || !strcmp(argv[i], "--no-check-certificate")) verify = 0;
        else if (!strncmp(argv[i], "--ca-certificate=", 17)) cafile = argv[i] + 17;
        else arg = argv[i];
    }
    if (!arg) { fprintf(stderr, "usage: wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL\n"); return 2; }
    static char url[4096], host[256], path[4096], loc[4096], val[64], req[4500];   /* CDN redirects carry long signed URLs */
    snprintf(url, sizeof url, "%s", arg);
    int https, port, status = 0;
    static char buf[2048], head[32768];          /* sites send long headers (CSP) */
    long hn = 0, take = 0, k = 0, t0 = 0;
    char *e = 0;
    for (int redir = 0;; redir++) {
        if (parse(url, &https, host, sizeof host, &port, path, sizeof path) < 0) {
            fprintf(stderr, "wget: only http:// and https:// URLs\n");
            return 1;
        }
        t0 = uptime();                          /* the time includes the connection and handshake */
        if (cconnect(host, port, https, verify) < 0) return 1;
        int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: trinix-wget\r\nConnection: close\r\n\r\n",
                         path, host);
        if (cwrite(req, n) < 0) return 1;
        hn = 0;
        e = 0;
        while (!e) {                    /* the header, and maybe the start of the body */
            if ((k = cread(buf, sizeof buf)) < 0) return 1;
            if (k == 0) { fprintf(stderr, "wget: no response\n"); return 1; }
            take = k < (long)sizeof head - 1 - hn ? k : (long)sizeof head - 1 - hn;
            memcpy(head + hn, buf, take);
            hn += take;
            head[hn] = 0;
            e = strstr(head, "\r\n\r\n");
            if (!e && hn >= (long)sizeof head - 1) { fprintf(stderr, "wget: header too long\n"); return 1; }
        }
        status = atoi(strchr(head, ' ') ? strchr(head, ' ') + 1 : "0");
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) &&
            header(head, e, "Location", loc, sizeof loc)) {
            if (redir == MAXREDIR) { fprintf(stderr, "wget: too many redirects\n"); return 1; }
            if (!quiet) fprintf(stderr, "HTTP %d, to %s\n", status, loc);
            if (loc[0] == '/') {                 /* the same server */
                char base[300];
                snprintf(base, sizeof base, "%s://%s:%d", https ? "https" : "http", host, port);
                snprintf(url, sizeof url, "%s%s", base, loc);
            } else snprintf(url, sizeof url, "%s", loc);
            cclose();
            continue;
        }
        break;
    }
    if (!out) {
        char *b = strrchr(path, '/');
        char *q = b ? strchr(b, '?') : 0;
        if (q) *q = 0;
        out = b && b[1] ? b + 1 : "index.html";
    }
    if (!quiet) fprintf(stderr, "HTTP %d%s, saving to %s\n", status, tls ? " over TLS 1.3" : "", out);
    if (status < 200 || status >= 300) { fprintf(stderr, "wget: server says %d\n", status); return 1; }
    int fd = strcmp(out, "-") ? open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644) : 1;
    if (fd < 0) { perror(out); return 1; }
    int tbenc = astb || header(head, e, "Content-Encoding", val, sizeof val) && strstr(val, "x-tbytes");
    long length = header(head, e, "Content-Length", val, sizeof val) ? atol(val) : -1;
    FILE *tf = 0;
    struct tbstate ts;
    memset(&ts, 0, sizeof ts);
    if (tbenc && !(tf = fd == 1 ? stdout : fdopen(fd, "wb"))) { perror(out); return 1; }
    long tlast = uptime(), total = 0;
    int progress = !quiet && isatty(2), shown = 0;
    char *p = buf + ((e + 4 - head) - (hn - take));       /* the body starts this far into buf */
    k = buf + k - p;
    for (;;) {
        if (k > 0 && tf) { if (tb_write(tf, (unsigned char *)p, k, &ts) < 0) { perror(out); return 1; } }
        else if (k > 0 && write(fd, p, k) != k) { perror(out); return 1; }
        total += k > 0 ? k : 0;
        long now = uptime();
        if (progress && now - tlast >= 250) {    /* four times a second */
            long ms = now - t0 > 0 ? now - t0 : 1;
            if (length > 0) fprintf(stderr, "\r%3ld%%  %ld KB  %ld KB/s  ", total * 100 / length, total / 1024, total * 1000 / 1024 / ms);
            else fprintf(stderr, "\r%ld KB  %ld KB/s  ", total / 1024, total * 1000 / 1024 / ms);
            tlast = now;
            shown = 1;
        }
        if (length >= 0 && total >= length) break;
        if ((k = cread(buf, sizeof buf)) < 0) return 1;
        if (k == 0) break;
        p = buf;
    }
    cclose();
    long ms = uptime() - t0 > 0 ? uptime() - t0 : 1;
    if (shown) fprintf(stderr, "\r%*s\r", 40, "");
    if (length >= 0 && total < length) { fprintf(stderr, "wget: the connection closed after %ld of %ld bytes\n", total, length); return 1; }
    if (tf) { tb_flush(tf, &ts); if (fflush(tf)) { perror(out); return 1; } }
    if (!quiet) fprintf(stderr, "%ld bytes in %ld.%02ld s (%ld KB/s)%s\n", total, ms / 1000, ms % 1000 / 10,
                        total * 1000 / 1024 / ms, tbenc ? ", trytes, decoded" : "");
    if (tf && tf != stdout) fclose(tf);
    else if (fd > 1) close(fd);
    return 0;
}
