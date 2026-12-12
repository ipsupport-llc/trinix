/* Static files, directory listings, and the health endpoint. */
#include "httpd.h"
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

/* does path stay under DIR once its links are followed? */
static int inside(char *path, char *root)
{
    char real[PATH_MAX];
    size_t n = strlen(root);
    if (!realpath(path, real)) return 0;
    return !strcmp(root, "/") || (!strncmp(real, root, n) && (real[n] == '/' || !real[n]));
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

static void health(struct conn *c)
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
    reply(c, 200, "OK", "application/json", n, 0);
    payload(c, body, n);
    finish_reply(c);
}

void static_close(struct conn *c)
{
    c->scanning = 0;
    if (c->file >= 0) { close(c->file); c->file = -1; }
    if (c->encoded) { fclose(c->encoded); c->encoded = 0; }
    if (c->listing) { closedir(c->listing); c->listing = 0; }
    free(c->listing_url);
    c->listing_url = 0;
}

static void listing_start(struct conn *c, char *path, char *url)
{
    if (!c->head) {
        c->listing = opendir(path);
        c->listing_url = strdup(url);
        if (!c->listing || !c->listing_url) {
            static_close(c);
            error_reply(c, 403, "Forbidden");
            return;
        }
    }
    reply(c, 200, "OK", "text/html", -1, 0);
    if (c->head) finish_reply(c);
    else {
        char line[PATH_MAX + 64];
        int n = snprintf(line, sizeof line, "<html><body><h1>Index of %s</h1><ul>\n", url);
        payload(c, line, n);
    }
}

static void file_header(struct conn *c, char *type, int encoded)
{
    reply(c, 200, "OK", type, encoded ? -1 : c->file_left, encoded);
    if (c->head) {
        static_close(c);
        finish_reply(c);
    }
}

void static_start(struct conn *c, struct site *site, char *url)
{
    if (health_on && (!strcmp(url, "/health") || !strncmp(url, "/health?", 8))) {
        health(c);
        return;
    }
    if (strstr(url, "..")) { error_reply(c, 403, "Forbidden"); return; }
    char *query = strchr(url, '?');
    if (query) *query = 0;
    char path[PATH_MAX], idx[PATH_MAX];
    char *root = site->root ? site->root : default_site.root;
    char *name = path;
    int n = snprintf(path, sizeof path, "%s%s", root, url);
    struct stat st;
    if (n >= (int)sizeof path || stat(path, &st) < 0 || !inside(path, root)) {
        char *msg = "404 Not Found\n";
        reply(c, 404, "Not Found", "text/plain", strlen(msg), 0);
        payload(c, msg, strlen(msg));
        finish_reply(c);
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        n = snprintf(idx, sizeof idx, "%s/%s", path, site->index_name);
        if (n < (int)sizeof idx && stat(idx, &st) == 0 && inside(idx, root)) name = idx;
        else if (site->listing) { listing_start(c, path, url); return; }
        else { error_reply(c, 403, "Forbidden"); return; }
    }
    c->file = open(name, O_RDONLY | O_NONBLOCK);
    if (c->file < 0 || fstat(c->file, &st) < 0 || !S_ISREG(st.st_mode)) {
        static_close(c);
        error_reply(c, 403, "Forbidden");
        return;
    }
    c->file_left = st.st_size;
#ifdef __trivm__
    /* Detect wide trytes in bounded steps before committing the header. */
    c->scanning = 1;
    c->file_type = mime(name);
#else
    file_header(c, mime(name), 0);
#endif
}

#ifdef __trivm__
static void scan_file(struct conn *c)
{
    char b[PIECE];
    long n = read(c->file, b, sizeof b);
    if (n < 0) {
        if (!retry_io()) { static_close(c); error_reply(c, 500, "Internal Server Error"); }
        return;
    }
    int encoded = 0;
    for (long i = 0; i < n; i++)
        if (b[i] < 0 || b[i] > 255) { encoded = 1; break; }
    c->deadline = now_ms() + keepalive_secs * 1000;
    if (n && !encoded) return;
    c->scanning = 0;
    if (lseek(c->file, 0, SEEK_SET) < 0) {
        static_close(c);
        error_reply(c, 500, "Internal Server Error");
        return;
    }
    if (encoded && !c->head) {
        c->encoded = fdopen(c->file, "rb");
        if (!c->encoded) { static_close(c); error_reply(c, 500, "Internal Server Error"); return; }
        c->file = -1;
        memset(&c->tb, 0, sizeof c->tb);
    }
    file_header(c, c->file_type, encoded);
}
#endif

static void listing_step(struct conn *c)
{
    char line[PATH_MAX + 2 * NAME_MAX + 64];
    for (int i = 0; i < 16; i++) {
        struct dirent *de = readdir(c->listing);
        if (!de) {
            payload(c, "</ul></body></html>\n", 20);
            static_close(c);
            finish_reply(c);
            return;
        }
        if (de->d_name[0] == '.') continue;
        char *u = c->listing_url;
        int n = snprintf(line, sizeof line, "<li><a href=\"%s%s%s\">%s</a></li>\n",
                         u, u[strlen(u) - 1] == '/' ? "" : "/", de->d_name, de->d_name);
        if (n >= (int)sizeof line) n = sizeof line - 1;
        payload(c, line, n);
        return;
    }
}

int static_pending(struct conn *c)
{
    return c->file >= 0 || c->encoded || c->listing;
}

void static_step(struct conn *c)
{
#ifdef __trivm__
    if (c->scanning) { scan_file(c); return; }
#endif
    if (c->listing) { listing_step(c); return; }
    char buf[PIECE];
    long n = 0;
    if (c->encoded) n = tb_read(c->encoded, (unsigned char *)buf, sizeof buf, &c->tb);
    else if (c->file_left) {
        long want = c->file_left < (long)sizeof buf ? c->file_left : (long)sizeof buf;
        n = read(c->file, buf, want);
        if (n < 0 && retry_io()) return;
        if (n <= 0) { c->dead = 1; return; }
        c->file_left -= n;
    }
    if (n > 0) payload(c, buf, n);
    if (!n || (!c->encoded && !c->file_left)) {
        static_close(c);
        finish_reply(c);
    }
}
