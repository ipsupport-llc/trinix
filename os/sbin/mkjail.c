/* mkjail [-s] DIR [NAME] - make DIR a tree a jail can run in (jail(8)):
 * a copy of the running base (/usr, the active tree, without /usr/src
 * unless -s and without the network's weights in /usr/share/nn), /bin,
 * /sbin and /lib as links into it, an /etc of its own, /dev with the
 * harmless devices (no console, no disk), and the usual empty
 * directories (/proc among them: the kernel shows the jail's processes
 * there). A copy, not links: the jail's root may change its files,
 * and they must not be the host's. NAME is its hostname (default: the
 * last part of DIR). It counts the files first and stops, having made
 * nothing but DIR, when the disk has too few inodes left for them. */
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include <sys/statvfs.h>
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

int main(int argc, char **argv)
{
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-s")) { with_src = 1; i++; }
    if (i >= argc || argc - i > 2) {
        fprintf(stderr, "usage: mkjail [-s] DIR [HOSTNAME]\n");
        return 2;
    }
    char *root = argv[i], *host = i + 1 < argc ? argv[i + 1] : 0;
    if (getuid() != 0) die("only root makes jails", 0);
    if (root[0] != '/' || !strcmp(root, "/")) die("give an absolute path that is not /", root);
    if (!host) host = strrchr(root, '/') + 1;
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
    char *dirs[] = { "etc", "dev", "dev/pts", "proc", "home", "pkg", "var", "var/run", "var/log", "var/db", "var/www", 0 };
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
    char *etc[] = { "profile", "hosts", "resolv.conf", "pkg.conf", "termcap", "rc.subr", "crontab", "motd", 0 };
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
