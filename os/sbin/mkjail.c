/* mkjail [-s] DIR [NAME] - make DIR a tree a jail can run in (jail(8)):
 * a copy of the running base (/usr, the active tree, without /usr/src
 * unless -s and without the network's weights in /usr/share/nn), /bin,
 * /sbin and /lib as links into it, an /etc of its own, /dev with the
 * harmless devices (no console, no disk), and the usual empty
 * directories (/proc among them: the kernel shows the jail's processes
 * there). A copy, not links: the jail's root may change its files,
 * and they must not be the host's. NAME is its hostname (default: the
 * last part of DIR). It counts the files first and stops, having made
 * nothing but DIR, when the disk has too few inodes left for them.
 *
 * mkjail [-s] [--nonet] -n NAME - the whole jail in one go: the tree in
 * /jails/NAME, a block for it in /etc/jail.conf, the jail service on at
 * boot (NAME added to jail_list when that names jails), and the jail
 * started. --nonet: a jail without network (ip4 = disable). */
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include <sys/statvfs.h>
#include <sys/jail.h>
#include <limits.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *prog = "mkjail";
static int with_src;
static long nfiles;

static void die(char *what, char *path)
{
    fprintf(stderr, "%s: %s%s%s\n", prog, path ? path : "", path ? ": " : "", what);
    exit(1);
}

static void join(char *out, char *a, char *b)
{
    if (strlen(a) + strlen(b) + 2 > PATH_MAX) die("path too long", a);
    sprintf(out, "%s/%s", a, b);
}

static void copy_file(char *from, char *to, struct stat *st)
{
    char buf[2187];
    int in = open(from, O_RDONLY), out;
    if (in < 0) die(strerror(errno), from);
    out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) die(strerror(errno), to);
    long n;
    while ((n = read(in, buf, sizeof buf)) > 0)
        if (write(out, buf, n) != n) die(strerror(errno), to);
    if (n < 0) die(strerror(errno), from);
    close(in);
    close(out);
    chown(to, st->st_uid, st->st_gid);
    chmod(to, st->st_mode & 07777);
    nfiles++;
}

/* skip under /usr: the sources (unless -s) and the network's weights */
static int skipped(char *from)
{
    if (!strcmp(from, "/usr/src")) return !with_src;
    return !strcmp(from, "/usr/share/nn");
}

/* the inodes a copy of from takes (skipped() left out), and in
 * *bytes the size of its files */
static long count_tree(char *from, long *bytes)
{
    struct stat st;
    if (lstat(from, &st) < 0) return 1;
    if (!S_ISDIR(st.st_mode)) { if (S_ISREG(st.st_mode)) *bytes += st.st_size; return 1; }
    long n = 1;
    DIR *d = opendir(from);
    if (!d) return n;
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        char a[PATH_MAX];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        join(a, from, e->d_name);
        if (!skipped(a)) n += count_tree(a, bytes);
    }
    closedir(d);
    return n;
}

static void copy_tree(char *from, char *to)
{
    struct stat st;
    if (lstat(from, &st) < 0) die(strerror(errno), from);
    if (S_ISLNK(st.st_mode)) {
        char t[PATH_MAX];
        long n = readlink(from, t, sizeof t - 1);
        if (n < 0) die(strerror(errno), from);
        t[n] = 0;
        if (symlink(t, to) < 0) die(strerror(errno), to);
        return;
    }
    if (S_ISREG(st.st_mode)) { copy_file(from, to, &st); return; }
    if (!S_ISDIR(st.st_mode)) return;          /* devices and FIFOs are not part of a base */
    if (mkdir(to, 0700) < 0 && errno != EEXIST) die(strerror(errno), to);
    DIR *d = opendir(from);
    if (!d) die(strerror(errno), from);
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        char a[PATH_MAX], b[PATH_MAX];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        join(a, from, e->d_name);
        if (skipped(a)) continue;
        join(b, to, e->d_name);
        copy_tree(a, b);
    }
    closedir(d);
    chown(to, st.st_uid, st.st_gid);
    chmod(to, st.st_mode & 07777);
}

static void mk(char *root, char *rel, int mode)
{
    char p[PATH_MAX];
    join(p, root, rel);
    if (mkdir(p, mode) < 0 && errno != EEXIST) die(strerror(errno), p);
    chmod(p, mode);
}

static void link_to(char *root, char *rel, char *target)
{
    char p[PATH_MAX];
    join(p, root, rel);
    unlink(p);
    if (symlink(target, p) < 0) die(strerror(errno), p);
}

static void node(char *root, char *rel, int major, int minor)
{
    char p[PATH_MAX];
    join(p, root, rel);
    unlink(p);
    if (mknod(p, S_IFCHR | 0666, makedev(major, minor)) < 0) die(strerror(errno), p);
}

/* a copy of the host's /etc/NAME, when there is one */
static void etc_copy(char *root, char *name)
{
    char from[PATH_MAX], to[PATH_MAX];
    struct stat st;
    join(from, "/etc", name);
    join(to, root, "etc");
    join(to, to, name);
    if (stat(from, &st) == 0 && S_ISREG(st.st_mode)) copy_file(from, to, &st);
}

static FILE *etc_new(char *root, char *name, int mode)
{
    char p[PATH_MAX];
    join(p, root, "etc");
    join(p, p, name);
    FILE *f = fopen(p, "w");
    if (!f) die(strerror(errno), p);
    chmod(p, mode);
    return f;
}

/* the system's accounts (ids below 1000) of /etc/passwd or /etc/group,
 * and for shadow those accounts locked: a jail is entered with jexec,
 * not with a password of the host's */
static void accounts(char *root, char *name, int field, int shadow)
{
    char line[1024], users[64][32];
    int nu = 0;
    FILE *in = fopen(shadow ? "/etc/passwd" : name[0] == 'p' ? "/etc/passwd" : "/etc/group", "r");
    FILE *out = etc_new(root, name, shadow ? 0600 : 0644);
    if (!in) die("cannot read the host's accounts", name);
    while (fgets(line, sizeof line, in)) {
        char copy[1024], *f[8];
        int n = 0;
        strcpy(copy, line);
        for (char *p = copy; n < 8; n++) {
            f[n] = p;
            char *c = strchr(p, ':');
            if (!c) { n++; break; }
            *c = 0;
            p = c + 1;
        }
        if (n <= field || atol(f[field]) >= 1000) continue;
        if (!shadow) { fputs(line, out); continue; }
        if (nu < 64) { strncpy(users[nu], f[0], 31); users[nu++][31] = 0; }
    }
    for (int i = 0; i < nu; i++) fprintf(out, "%s:*:0:0:99999:7:::\n", users[i]);
    fclose(in);
    fclose(out);
}

/* the tree in root, hostname host; 0, or 1 having said why not */
static int make_tree(char *root, char *host)
{
    char usr[PATH_MAX];
    if (mkdir(root, 0755) < 0 && errno != EEXIST) die(strerror(errno), root);
    join(usr, root, "usr");
    struct stat st;
    if (stat(usr, &st) == 0) die("there is a /usr already: a jail is made once", root);
    /* room first: a copy that ran out would leave the disk with no inode
     * free (a trivm disk has a fixed number, and two base trees take most) */
    long bytes = 0, need = count_tree("/usr", &bytes) + 80, freei;
    struct statvfs sv;
    if (statvfs(root, &sv) == 0) {
        long bs = (long)sv.f_bsize > 0 ? (long)sv.f_bsize : 1;
        long blocks = bytes / bs + need + bytes / bs / 100 + 64;   /* a block a file's tail, indirect blocks */
        if ((freei = (long)sv.f_favail) < need) {
            fprintf(stderr, "%s: %s: a jail needs about %ld inodes (files), the disk has %ld free; "
                            "nothing was copied (df -i; on the host: trinix grow)\n", prog, root, need, freei);
            return 1;
        }
        if ((long)sv.f_bavail < blocks) {
            fprintf(stderr, "%s: %s: a jail needs about %ld blocks, the disk has %ld free; "
                            "nothing was copied (df; on the host: trinix grow --blocks N)\n", prog, root, blocks, (long)sv.f_bavail);
            return 1;
        }
    }
    copy_tree("/usr", usr);
    char *dirs[] = { "etc", "etc/ssl", "etc/ssl/certs", "dev", "dev/pts", "proc", "home", "pkg", "var", "var/run", "var/log", "var/db", "var/www", 0 };
    for (int k = 0; dirs[k]; k++) mk(root, dirs[k], 0755);
    mk(root, "root", 0700);
    mk(root, "tmp", 01777);
    link_to(root, "bin", "/usr/bin");
    link_to(root, "sbin", "/usr/sbin");
    link_to(root, "lib", "/usr/lib");
    link_to(root, "etc/rc.d", "/usr/etc/rc.d");
    link_to(root, "etc/defaults", "/usr/etc/defaults");
    /* devices: no console and no disk (the kernel refuses them in a jail anyway) */
    node(root, "dev/null", 2, 0);
    node(root, "dev/zero", 3, 0);
    node(root, "dev/random", 4, 0);
    node(root, "dev/urandom", 4, 0);
    node(root, "dev/tty", 8, 0);
    for (int k = 0; k < 8; k++) {
        char a[16], b[16];
        sprintf(a, "dev/pty%d", k);
        sprintf(b, "dev/pts/%d", k);
        node(root, a, 6, k);
        node(root, b, 7, k);
    }
    char *etc[] = { "profile", "hosts", "resolv.conf", "pkg.conf", "termcap", "rc.subr", "crontab", "motd",
                    "ssl/certs/ca-certificates.crt", 0 };
    for (int k = 0; etc[k]; k++) etc_copy(root, etc[k]);
    accounts(root, "passwd", 2, 0);
    accounts(root, "group", 2, 0);
    accounts(root, "shadow", 2, 1);
    FILE *f = etc_new(root, "hostname", 0644);
    fprintf(f, "%s\n", host);
    fclose(f);
    f = etc_new(root, "rc.conf", 0644);
    fprintf(f, "# /etc/rc.conf of the jail %s: its services (sysrc NAME_enable=YES),\n"
               "# started by jail(8) with exec.start = \"service -A start\"\n", host);
    fclose(f);
    printf("%s: a jail tree in %s (%ld files copied from the base)\n", prog, root, nfiles);
    return 0;
}

/* NAME as a jail's name: letters, digits, - and _, not all digits
 * (jexec takes a number for a jid), shorter than struct jailinfo's 32 */
static int good_name(char *s)
{
    int digits = 1;
    if (!*s || strlen(s) > 31) return 0;
    for (char *p = s; *p; p++) {
        if (!(*p >= 'a' && *p <= 'z') && !(*p >= 'A' && *p <= 'Z') && !(*p >= '0' && *p <= '9') && *p != '-' && *p != '_')
            return 0;
        if (*p < '0' || *p > '9') digits = 0;
    }
    return !digits;
}

/* a block "NAME {" in /etc/jail.conf */
static int in_conf(char *name)
{
    char line[1024];
    int found = 0;
    long n = strlen(name);
    FILE *f = fopen("/etc/jail.conf", "r");
    if (!f) return 0;
    while (!found && fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, name, n)) continue;
        p += n;
        while (*p == ' ' || *p == '\t') p++;
        found = *p == '{';
    }
    fclose(f);
    return found;
}

static int running(char *name)
{
    struct jailinfo ji;
    for (int jid = 1; (jid = jail_get(jid, 1, &ji)) > 0; jid++)
        if (!strcmp(ji.name, name)) return 1;
    return 0;
}

/* jail_list of /etc/rc.conf (the last one set there; empty by default) */
static void jail_list(char *out, int size)
{
    char line[1024];
    out[0] = 0;
    FILE *f = fopen("/etc/rc.conf", "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "jail_list=", 10)) continue;
        char *v = line + 10, *e;
        if (*v == '"' || *v == '\'') {
            char q = *v++;
            if ((e = strchr(v, q)) != 0) *e = 0;
        } else if ((e = strpbrk(v, " \t\n#")) != 0) *e = 0;
        strncpy(out, v, size - 1);
        out[size - 1] = 0;
    }
    fclose(f);
}

static int listed(char *list, char *name)
{
    long n = strlen(name);
    for (char *p = list; (p = strstr(p, name)) != 0; p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == 0 || p[n] == ' ')) return 1;
    return 0;
}

static int sysrc(char *assign)
{
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "sysrc '%s' > /dev/null", assign);
    fflush(stdout);
    return system(cmd) == 0;
}

static int make_jail(char *name, int nonet)
{
    char root[PATH_MAX], list[900], assign[1000];
    if (!good_name(name)) die("a jail's name is letters, digits, - and _ (not only digits), at most 31", name);
    if (getuid() != 0) die("only root makes jails", 0);
    if (in_conf(name)) die("/etc/jail.conf has a jail of that name already", name);
    if (running(name)) die("a jail of that name runs already (jls)", name);
    join(root, "/jails", name);
    struct stat st;
    if (stat(root, &st) == 0) die("is there already: remove it, or take another name", root);
    if (mkdir("/jails", 0755) < 0 && errno != EEXIST) die(strerror(errno), "/jails");
    if (make_tree(root, name)) return 1;
    FILE *f = fopen("/etc/jail.conf", "a");
    if (!f) die(strerror(errno), "/etc/jail.conf");
    fprintf(f, "\n%s {\n"
               "    path = \"%s\";\n"
               "    host.hostname = \"%s\";\n"
               "%s"
               "    exec.start = \"service -A start\";\n"
               "    exec.stop = \"service -A stop\";\n"
               "    persist;\n"
               "}\n", name, root, name, nonet ? "    ip4 = disable;\n" : "");
    if (fclose(f)) die(strerror(errno), "/etc/jail.conf");
    printf("%s: %s added to /etc/jail.conf\n", prog, name);
    if (!sysrc("jail_enable=YES")) die("sysrc jail_enable=YES failed", 0);
    jail_list(list, sizeof list);
    if (list[0] && !listed(list, name)) {
        if (strchr(list, '\'')) die("jail_list in /etc/rc.conf has a quote: add the jail to it yourself", 0);
        snprintf(assign, sizeof assign, "jail_list=%s %s", list, name);
        if (!sysrc(assign)) die("sysrc jail_list failed", 0);
        printf("%s: jail_list: %s %s\n", prog, list, name);
    }
    printf("%s: jails start at boot (jail_enable=YES); starting %s\n", prog, name);
    fflush(stdout);
    execl("/sbin/jail", "jail", "-c", name, (char *)0);
    die(strerror(errno), "/sbin/jail");
    return 1;
}

static int usage(void)
{
    fprintf(stderr, "usage: mkjail [-s] DIR [HOSTNAME]\n"
                    "       mkjail [-s] [--nonet] -n NAME\n");
    return 2;
}

int main(int argc, char **argv)
{
    int i = 1, nonet = 0;
    char *name = 0;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-s")) with_src = 1;
        else if (!strcmp(argv[i], "--nonet")) nonet = 1;
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) name = argv[++i];
        else return usage();
    }
    if (name) return i < argc ? usage() : make_jail(name, nonet);
    if (nonet || i >= argc || argc - i > 2) return usage();
    char *root = argv[i], *host = i + 1 < argc ? argv[i + 1] : 0;
    if (getuid() != 0) die("only root makes jails", 0);
    if (root[0] != '/' || !strcmp(root, "/")) die("give an absolute path that is not /", root);
    if (!host) host = strrchr(root, '/') + 1;
    return make_tree(root, host);
}
