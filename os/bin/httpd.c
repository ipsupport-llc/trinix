/* httpd [-p PORT] [-d DIR] [-u USER] - a small HTTP/1.0 file server:
 * GET and HEAD of files under DIR (default /var/www, else the current
 * directory), directory listings, one child process per connection.
 * With -u it binds its port (below 1024 only root may) and then runs as
 * USER, with that user's group and supplementary groups: the service
 * runs it as httpd (/etc/rc.d/httpd).
 * A file with trytes outside 0..255 (a program, say) goes out in the
 * byte view, marked "Content-Encoding: x-tbytes"; wget decodes it.
 * GET /health answers 200 with the system's state in JSON (for a
 * monitor on the host: trivm -N 8080:80, curl 127.0.0.1:8080/health). */
#include <errno.h>
#include <stdio.h>
#include <sys/utsname.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <tbytes.h>
#include <pwd.h>
#include <grp.h>
#include <limits.h>
#include <syslog.h>

static int tbenc;                      /* this reply is in the byte view */
static char *method = "-", *target = "-";
static char peer_ip[16];
static char root[PATH_MAX];            /* DIR, its real path */

/* all of b out: a socket may take only part of it at a time */
static int writeall(int c, char *b, long n)
{
    while (n > 0) {
        long k = write(c, b, n);
        if (k < 0 && errno == EINTR) continue;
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

static void serve(int c)
{
    char req[1024], path[512], line[512];
    long n = 0, k;
    while (n < (long)sizeof req - 1 && (k = read(c, req + n, sizeof req - 1 - n)) > 0) {
        n += k;
        req[n] = 0;
        if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n")) break;
    }
    req[n] = 0;
    char *m = req, *u = strchr(req, ' ');
    if (!u) { reply(c, 400, "Bad Request", "text/plain", 0); return; }
    *u++ = 0;
    u[strcspn(u, " \r\n")] = 0;           /* "GET /x\r\n": no version, the line ends */
    int head = !strcmp(m, "HEAD");
    method = head ? "HEAD" : !strcmp(m, "GET") ? "GET" : "OTHER";
    target = u;
    if (strcmp(m, "GET") && !head) { reply(c, 501, "Not Implemented", "text/plain", 0); return; }
    if (!strcmp(u, "/health") || !strncmp(u, "/health?", 8)) { health(c, head); return; }
    if (strstr(u, "..")) { reply(c, 403, "Forbidden", "text/plain", 0); return; }
    char *q = strchr(u, '?');
    if (q) *q = 0;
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
        snprintf(idx, sizeof idx, "%s/index.html", path);
        if (stat(idx, &st) == 0 && inside(idx)) strcpy(path, idx);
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
        FILE *f = fdopen(fd, "rb");
        struct tbstate ts;
        unsigned char b[2187];
        memset(&ts, 0, sizeof ts);
        while (f && (k = tb_read(f, b, sizeof b, &ts)) > 0) if (writeall(c, (char *)b, k) < 0) break;
        if (f) fclose(f);
        return;
    }
    if (!head)
        while ((k = read(fd, buf, sizeof buf)) > 0) if (writeall(c, buf, k) < 0) break;
    close(fd);
}

int main(int argc, char **argv)
{
    int port = 80;
    char *dir = 0, *user = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) user = argv[++i];
        else { fprintf(stderr, "usage: httpd [-p PORT] [-d DIR] [-u USER]\n"); return 2; }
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
            if (!inet_ntop(AF_INET, &peer.sin_addr, peer_ip, sizeof peer_ip))
                strcpy(peer_ip, "-");
            serve(c);
            close(c);
            _exit(0);
        }
        if (pid < 0) syslog(LOG_ERR, "fork: %s", strerror(errno));
        close(c);
        while (waitpid(-1, 0, WNOHANG) > 0) ;
    }
}
