/* QEMU guest agent. One bounded JSON object per line, with a byte
 * outside UTF-8 to discard a partial request on reconnect. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/utsname.h>
#include <sys/statvfs.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <arpa/inet.h>

#define PORT "/dev/vport/org.qemu.guest_agent.0"
static char line[8192], reply[16384];
static long used;
static int fd;

/* Keep spans into the request, including the quotes. This also lets
 * sync return an integer wider than the machine's word unchanged. */
struct token { char *start, *end; int next; };
static struct token tokens[128];
static int nt;
static char *pos;

static void space(void)
{
    while (*pos == ' ' || *pos == '\t' || *pos == '\r') pos++;
}

static int integer(void)
{
    if (*pos == '-') pos++;
    if (*pos < '0' || *pos > '9') return 0;
    if (*pos == '0') pos++;
    else while (*pos >= '0' && *pos <= '9') pos++;
    return 1;
}

static int parse(int depth)
{
    if (depth > 12 || nt >= 128) return 0;
    space();
    struct token *t = &tokens[nt++];
    t->start = pos;
    if (*pos == '"') {
        pos++;
        while (*pos != '"') {
            if ((unsigned char)*pos < 32) return 0;
            if (*pos == '\\') {
                pos++;
                if (*pos == 'u') {
                    for (int i = 0; i < 4; i++)
                        if (!*++pos || !strchr("0123456789abcdefABCDEF", *pos)) return 0;
                } else if (!*pos || !strchr("\"\\/bfnrt", *pos)) return 0;
            }
            pos++;
        }
        pos++;
    } else if (*pos == '{' || *pos == '[') {
        int end = *pos++ == '{' ? '}' : ']';
        space();
        if (*pos != end) for (;;) {
            if (end == '}') {
                if (*pos != '"' || !parse(depth + 1)) return 0;
                space();
                if (*pos++ != ':') return 0;
            }
            if (!parse(depth + 1)) return 0;
            space();
            if (*pos != ',') break;
            pos++;
            space();
        }
        if (*pos++ != end) return 0;
    } else if (!strncmp(pos, "true", 4) || !strncmp(pos, "null", 4)) pos += 4;
    else if (!strncmp(pos, "false", 5)) pos += 5;
    else if (!integer()) return 0;
    t->end = pos;
    t->next = nt;
    return 1;
}

static int eq(int i, char *s)
{
    if (i < 0) return 0;
    struct token *t = &tokens[i];
    return *t->start == '"' && t->end - t->start == (long)strlen(s) + 2 &&
           !strncmp(t->start + 1, s, strlen(s));
}

static int field(int obj, char *key)
{
    if (obj < 0 || *tokens[obj].start != '{') return -1;
    for (int i = obj + 1; i < tokens[obj].next; i = tokens[i + 1].next)
        if (eq(i, key)) return i + 1;
    return -1;
}

static void add(char *fmt, ...)
{
    if (used >= (long)sizeof reply) return;
    va_list ap;
    va_start(ap, fmt);
    long n = vsnprintf(reply + used, sizeof reply - used, fmt, ap);
    va_end(ap);
    if (n < 0) used = sizeof reply;
    else used += n;
}

static void raw(int i)
{
    struct token *t = &tokens[i];
    char c = *t->end;
    *t->end = 0;
    add("%s", t->start);
    *t->end = c;
}

static void quote(char *s)
{
    add("\"");
    for (; *s; s++) {
        int c = (unsigned char)*s;
        if (c == '"' || c == '\\') add("\\%c", c);
        else if (c < 32) add("\\u%04x", c);
        else add("%c", c);
    }
    add("\"");
}

static void osinfo(void)
{
    struct utsname u;
    uname(&u);
    add("{\"machine\":"); quote(u.machine);
    add(",\"kernel-release\":"); quote(u.release);
    add(",\"kernel-version\":"); quote(u.version);
    FILE *fp = fopen("/etc/os-release", "r");
    if (!fp) fp = fopen("/usr/lib/os-release", "r");
    if (fp) {
        char buf[512];
        while (fgets(buf, sizeof buf, fp)) {
            char *v = strchr(buf, '=');
            if (!v) continue;
            *v++ = 0;
            char *keys[] = {"NAME", "ID", "VERSION", "VERSION_ID", "PRETTY_NAME"};
            char *names[] = {"name", "id", "version", "version-id", "pretty-name"};
            for (int i = 0; i < 5; i++) if (!strcmp(buf, keys[i])) {
                v[strcspn(v, "\r\n")] = 0;
                long n = strlen(v);
                if (n >= 2 && (*v == '"' || *v == '\'') && *v == v[n-1]) {
                    v[n-1] = 0;
                    v++;
                }
                add(",\"%s\":", names[i]);
                quote(v);
            }
        }
        fclose(fp);
    }
    add("}");
}

static void interfaces(void)
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0), first = 1;
    add("[");
    for (int i = 1; sock >= 0 && i <= 4; i++) {
        struct ifreq r;
        r.ifr_v[0] = i;
        if (ioctl(sock, SIOCGIFNAME, &r) < 0) continue;
        add("%s{\"name\":", first ? "" : ",");
        first = 0;
        quote(r.ifr_name);
        long *v = r.ifr_v;
        if (!ioctl(sock, SIOCGIFHWADDR, &r))
            add(",\"hardware-address\":\"%02lx:%02lx:%02lx:%02lx:%02lx:%02lx\"",
                v[0], v[1], v[2], v[3], v[4], v[5]);
        if (!ioctl(sock, SIOCGIFADDR, &r) && v[0]) {
            struct in_addr a;
            a.s_addr = htonl((in_addr_t)v[0]);
            char ip[16];
            inet_ntop(AF_INET, &a, ip, sizeof ip);
            int prefix = 0;
            if (!ioctl(sock, SIOCGIFNETMASK, &r))
                for (unsigned long m = v[0]; m; m /= 2) prefix += m % 2;
            add(",\"ip-addresses\":[{\"ip-address-type\":\"ipv4\",\"ip-address\":\"%s\",\"prefix\":%d}]", ip, prefix);
        }
        add("}");
    }
    if (sock >= 0) close(sock);
    add("]");
}

enum { SYNC, DELIM, PING, INFO, OS, HOST, TIME, NET, FS, SHUT, STATUS, FREEZE, THAW, NCOMMAND };
static char *commands[] = {
    "guest-sync", "guest-sync-delimited", "guest-ping", "guest-info",
    "guest-get-osinfo", "guest-get-host-name", "guest-get-time",
    "guest-network-get-interfaces", "guest-get-fsinfo", "guest-shutdown",
    "guest-fsfreeze-status", "guest-fsfreeze-freeze", "guest-fsfreeze-thaw"
};

static void error(char *kind, char *desc)
{
    used = 0;
    add("{\"error\":{\"class\":\"%s\",\"desc\":\"%s\"}", kind, desc);
}

static void execute(int cmd, int args)
{
    if (cmd == DELIM) reply[used++] = (char)255;
    add("{\"return\":");
    switch (cmd) {
    case SYNC: case DELIM: {
        int i = field(args, "id");
        if (i < 0) break;
        pos = tokens[i].start;
        if (!integer() || pos != tokens[i].end) break;
        raw(i);
        return;
    }
    case PING: add("{}"); return;
    case INFO:
        add("{\"version\":\"1.0\",\"supported_commands\":[");
        for (int i = 0; i < NCOMMAND; i++)
            add("%s{\"name\":\"%s\",\"enabled\":true,\"success-response\":%s}",
                i ? "," : "", commands[i], i == SHUT ? "false" : "true");
        add("]}");
        return;
    case OS: osinfo(); return;
    case HOST: {
        char name[256];
        if (gethostname(name, sizeof name) < 0) break;
        add("{\"host-name\":"); quote(name); add("}");
        return;
    }
    case TIME: {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        add("%ld%09ld", ts.tv_sec, ts.tv_nsec);
        return;
    }
    case NET: interfaces(); return;
    case FS: {
        struct statvfs st;
        if (statvfs("/", &st) < 0) break;
        add("[{\"name\":\"root\",\"type\":\"tfs\",\"mountpoint\":\"/\",\"disk\":[],"
            "\"total-bytes\":%lu,\"used-bytes\":%lu}]", st.f_blocks * st.f_bsize,
            (st.f_blocks - st.f_bfree) * st.f_bsize);
        return;
    }
    case SHUT: {
        int i = field(args, "mode");
        char *opt = i < 0 || eq(i, "powerdown") ? "-p" :
                    eq(i, "halt") ? "-h" : eq(i, "reboot") ? "-r" : 0;
        if (!opt) break;
        execl("/bin/shutdown", "shutdown", opt, (char *)0);
        error("GenericError", "cannot run shutdown");
        return;
    }
    case STATUS: add("\"thawed\""); return;
    case FREEZE: case THAW: sync(); add("0"); return;
    default: error("CommandNotFound", "unknown guest command"); return;
    }
    error("GenericError", "invalid arguments or guest operation failed");
}

static int request(void)
{
    used = nt = 0;
    pos = line;
    int id = -1;
    if (!parse(0) || (space(), *pos) || *tokens[0].start != '{')
        error("GenericError", "invalid JSON request");
    else {
        int cmd = field(0, "execute"), args = field(0, "arguments"), i;
        id = field(0, "id");
        for (i = 0; i < NCOMMAND && !eq(cmd, commands[i]); i++) ;
        if (args >= 0 && *tokens[args].start != '{') error("GenericError", "expected arguments object");
        else execute(i, args);
    }
    if (id >= 0) { add(",\"id\":"); raw(id); }
    add("}\n");
    if (used >= (long)sizeof reply) return -1;
    for (long at = 0; at < used;) {
        long n = write(fd, reply + at, used - at);
        if (n <= 0) return -1;
        at += n;
    }
    return 0;
}

int main(void)
{
    fd = open(PORT, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror(PORT); return 1; }
    char buf[1024];
    long n, len = 0;
    while ((n = read(fd, buf, sizeof buf)) > 0)
        for (long i = 0; i < n; i++) {
            if ((unsigned char)buf[i] == 255) len = 0;
            else if (buf[i] == '\n') {
                if (len && len < (long)sizeof line) {
                    line[len] = 0;
                    if (request() < 0) return 1;
                }
                len = 0;
            } else if (!buf[i]) len = sizeof line;
            else if (len < (long)sizeof line) line[len++] = buf[i];
        }
    return 1;
}
