/* httpd configuration, virtual hosts and startup. */
#include "httpd.h"
#include <arpa/inet.h>
#include <errno.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <syslog.h>
#include <sys/wait.h>
#include <unistd.h>

#define CONF "/etc/httpd.conf"
#define BASECONF "/usr/etc/httpd.conf"

static char default_root[PATH_MAX];
struct site default_site = { .root = default_root, .index_name = "index.html", .listing = 1 };
struct host {
    char *names;                       /* its names, blank-separated */
    struct site site;
};
static struct host **hosts;            /* nhosts of them; as many as the config names */
static int nhosts, workers = 1;
int port = 80;
unsigned fcgi_secs = 30;
long max_body = 64L * 1024 * 1024;   /* a FastCGI request's body; 0: no limit */
int health_on = 1;
long keepalive_secs = 15, max_connections = 1024;

/* The longest matching prefix wins. Check local routes first for ties. */
struct route *froute(struct site *site, char *path)
{
    struct route *best = 0;
    size_t bl = 0;
    for (; site; site = site == &default_site ? 0 : &default_site) {
        for (int i = 0; i < site->nfcgi; i++) {
            struct route *r = &site->routes[i];
            size_t n = strlen(r->prefix);
            if (n == 1 && r->prefix[0] == '/') n = 0;   /* "/" routes every path */
            if ((!best || n > bl) &&
                (n == 0 || (!strncmp(path, r->prefix, n) &&
                (path[n] == '/' || path[n] == '?' || !path[n])))) {
                best = r;
                bl = n;
            }
        }
    }
    return best;
}

struct site *request_site(char *headers, char *hend)
{
    long n;
    char *name = headerval(headers, hend, "Host", &n);
    if (!name) return &default_site;
    char *colon = memchr(name, ':', n);
    if (colon) {
        for (char *p = colon + 1; p < name + n; p++)
            if (*p < '0' || *p > '9') return &default_site;
        n = colon - name;
    }
    for (int i = 0; i < nhosts; i++) {
        char *alias = hosts[i]->names;
        while (*alias) {
            size_t len = strcspn(alias, " \t");
            if (len == (size_t)n && !strncasecmp(alias, name, len))
                return &hosts[i]->site;
            alias += len;
            alias += strspn(alias, " \t");
        }
    }
    return &default_site;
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

static long positive(char *v)
{
    char *end;
    errno = 0;
    long n = strtol(v, &end, 10);
    return errno || *end || n < 1 || n > INT_MAX ? 0 : n;
}

static int yesno(char *v) { return !strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "1") ? 1 :
                                   !strcmp(v, "no") || !strcmp(v, "off") || !strcmp(v, "0") ? 0 : -1; }

static int add_route(struct site *site, char *prefix, char *addr)
{
    if (!*prefix || !*addr) return -1;
    struct route *more = realloc(site->routes, (site->nfcgi + 1) * sizeof *more);
    if (!more) return -1;
    site->routes = more;
    struct route *r = &site->routes[site->nfcgi];
    r->prefix = strdup(prefix);
    r->addr = strdup(addr);
    if (!r->prefix || !r->addr) return -1;
    site->nfcgi++;
    return 0;
}

static struct site *add_host(char *names)
{
    for (char *p = names; *p; p++) {
        if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._ \t", *p))
            return 0;
    }
    struct host **more = realloc(hosts, (nhosts + 1) * sizeof *more), *h = calloc(1, sizeof *h);
    if (!more || !h) { free(h); if (more) hosts = more; return 0; }
    hosts = more;
    if (!(h->names = strdup(names))) { free(h); return 0; }
    hosts[nhosts++] = h;
    struct site *site = &h->site;
    site->index_name = default_site.index_name;
    site->listing = default_site.listing;
    return site;
}

/* Resolve an explicit host root from the startup directory. */
static int resolve_root(struct site *site)
{
    if (!site->root) return 0;
    char real[PATH_MAX];
    struct stat st;
    if (!realpath(site->root, real) || stat(real, &st) < 0) return -1;
    if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
    char *root = strdup(real);
    if (!root) return -1;
    free(site->root);
    site->root = root;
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
    struct site *site = &default_site;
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
        else if (!strcmp(k, "host")) bad = !(site = add_host(v));
        else if (!strcmp(k, "root")) {
            char **root = site == &default_site ? &dir : &site->root;
            free(*root);
            bad = !(*root = strdup(v));
        }
        else if (!strcmp(k, "index")) bad = !(site->index_name = strdup(v));
        else if (!strcmp(k, "listing")) bad = (site->listing = yesno(v)) < 0;
        else if (!strcmp(k, "fastcgi")) {
            for (v2 = v; *v2 && *v2 != ' ' && *v2 != '\t'; v2++) ;
            if (*v2) *v2++ = 0;
            while (*v2 == ' ' || *v2 == '\t') v2++;
            bad = add_route(site, v, v2) < 0;
        } else if (site == &default_site && !strcmp(k, "port")) bad = (port = atoi(v)) <= 0 || port > 65535;
        else if (site == &default_site && !strcmp(k, "user")) user = strdup(v);
        else if (site == &default_site && !strcmp(k, "timeout")) bad = atoi(v) <= 0 || !(fcgi_secs = (unsigned)atoi(v));
        else if (site == &default_site && !strcmp(k, "keepalive_timeout"))
            bad = !(keepalive_secs = positive(v)) || keepalive_secs > LONG_MAX / 2000;
        else if (site == &default_site && !strcmp(k, "max_connections")) bad = !(max_connections = positive(v));
        else if (site == &default_site && !strcmp(k, "workers")) {
            workers = !strcmp(v, "auto") ? sysconf(_SC_NPROCESSORS_ONLN) : positive(v);
            bad = workers < 1;
        }
        else if (site == &default_site && !strcmp(k, "max_body")) bad = (max_body = size_arg(v)) < 0;
        else if (site == &default_site && !strcmp(k, "health")) bad = (health_on = yesno(v)) < 0;
        else {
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

static volatile sig_atomic_t stopping;

static void caught(int sig)
{
    if (sig != SIGCHLD) stopping = 1;
}

/* Block signals across fork and bookkeeping. sigsuspend closes the
 * race between checking for a dead worker and sleeping. */
static int supervise(int listener)
{
    pid_t *pid = calloc(workers, sizeof *pid);
    sigset_t mask, old;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    if (!pid || sigprocmask(SIG_BLOCK, &mask, &old)) return 1;
    signal(SIGTERM, caught);
    signal(SIGINT, caught);
    signal(SIGCHLD, caught);
    while (!stopping) {
        for (int i = 0; i < workers; i++) {
            if (pid[i]) continue;
            pid[i] = fork();
            if (pid[i] < 0) { perror("httpd: fork"); goto done; }
            if (!pid[i]) {
                signal(SIGTERM, SIG_DFL);
                signal(SIGINT, SIG_DFL);
                signal(SIGCHLD, SIG_DFL);
                sigprocmask(SIG_SETMASK, &old, 0);
                max_connections = max_connections / workers + (i < max_connections % workers);
                return serve(listener, 1);
            }
        }
        sigsuspend(&old);
        pid_t dead;
        while ((dead = waitpid(-1, 0, WNOHANG)) > 0)
            for (int i = 0; i < workers; i++)
                if (pid[i] == dead) pid[i] = 0;
    }
done:
    for (int i = 0; i < workers; i++) if (pid[i] > 0) kill(pid[i], SIGTERM);
    while (waitpid(-1, 0, 0) > 0 || errno == EINTR) ;
    free(pid);
    return stopping ? 0 : 1;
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
            if (add_route(&default_site, a, eq + 1) < 0) {
                fprintf(stderr, "httpd: -F %s: out of memory\n", a);
                return 2;
            }
        }
        else { fprintf(stderr, "usage: httpd [-f FILE] [-p PORT] [-d DIR] [-u USER] [-F PREFIX=ADDR]... [-t SECS] [-b SIZE]\n"); return 2; }
    }
    if (workers > max_connections) {
        fprintf(stderr, "httpd: workers exceeds max_connections\n");
        return 2;
    }
    struct rlimit lim;
    if (getrlimit(RLIMIT_NOFILE, &lim) == 0) {
        long share = 1 + (max_connections - 1) / workers;
        rlim_t want = lim.rlim_max;
        if (share <= (LONG_MAX - 16) / 2 && (rlim_t)(2 * share + 16) < want)
            want = 2 * share + 16;
        if (want > lim.rlim_cur) {
            lim.rlim_cur = want;
            if (setrlimit(RLIMIT_NOFILE, &lim) < 0) { perror("httpd: setrlimit"); return 1; }
        }
    }
    struct passwd *pw = 0;
    if (user && !(pw = getpwnam(user))) { fprintf(stderr, "httpd: no user %s\n", user); return 1; }
    if (!dir) dir = access("/var/www", R_OK) == 0 ? "/var/www" : ".";
    for (int i = 0; i < nhosts; i++)
        if (resolve_root(&hosts[i]->site) < 0) { perror(hosts[i]->site.root); return 1; }
    if (chdir(dir) < 0 || !realpath(".", default_root)) { perror(dir); return 1; }
    for (int i = 0; i < default_site.nfcgi; i++) resolve_route(&default_site.routes[i]);
    for (int i = 0; i < nhosts; i++)
        for (int j = 0; j < hosts[i]->site.nfcgi; j++) resolve_route(&hosts[i]->site.routes[j]);
    int s = stream_socket(AF_INET);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 512) < 0) {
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
    signal(SIGPIPE, SIG_IGN);
    if (pw) syslog(LOG_NOTICE, "serving %s on port %d as %s", dir, port, pw->pw_name);
    else syslog(LOG_NOTICE, "serving %s on port %d", dir, port);
    return workers == 1 ? serve(s, 0) : supervise(s);
}
