/* mount, umount - list, mount and unmount TFS file systems (mount(8))
 *
 *   mount                               list what is mounted
 *   mount [-r] [-o OPTS] DEV DIR        mount the TFS on block device DEV on DIR
 *   mount [-r] DIR | DEV                mount it as /etc/fstab says
 *   mount -a                            mount every fstab entry not noauto,
 *                                       fsck -p first where its pass is not 0
 *   mount -o remount,ro|rw DIR          make a mounted file system read-only or writable
 *   umount [-f] DIR | DEV               unmount it (/ : remount read-only)
 *   umount -a                           unmount all but /
 *
 * /etc/fstab (fstab(5)): DEVICE DIR TYPE OPTIONS DUMP PASS, # comments.
 * TYPE tfs is mounted; proc and devfs are always there; others are
 * passed over. OPTIONS: rw, ro, noauto (comma separated).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/wait.h>

#define FSTAB "/etc/fstab"

struct ent { char dev[64], dir[128], type[16], opts[64]; int pass; };

static int list(void)
{
    FILE *f = fopen("/proc/mounts", "r");
    char ln[256], dev[64], dir[128], type[32], opt[64];
    if (!f) { perror("/proc/mounts"); return 1; }
    while (fgets(ln, sizeof ln, f))
        if (sscanf(ln, "%63s %127s %31s %63s", dev, dir, type, opt) == 4)
            printf("%s on %s type %s (%s)\n", dev, dir, type, opt);
    fclose(f);
    return 0;
}

/* is word w in the comma list s? */
static int has_opt(const char *s, const char *w)
{
    size_t n = strlen(w);
    for (const char *p = s; *p;) {
        const char *e = strchr(p, ',');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k == n && !strncmp(p, w, n)) return 1;
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

/* the fstab entry i (from 0): 1, or 0 past the end; bad lines are skipped with a word */
static int fstab_at(int i, struct ent *e)
{
    FILE *f = fopen(FSTAB, "r");
    char ln[512];
    int k = 0, lineno = 0;
    if (!f) return 0;
    while (fgets(ln, sizeof ln, f)) {
        lineno++;
        char *p = ln;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || !*p) continue;
        int dump = 0;
        e->pass = 0;
        e->opts[0] = 0;
        int n = sscanf(p, "%63s %127s %15s %63s %d %d", e->dev, e->dir, e->type, e->opts, &dump, &e->pass);
        if (n < 3) {
            if (i == 0) fprintf(stderr, "mount: %s line %d: want DEVICE DIR TYPE [OPTIONS DUMP PASS]\n", FSTAB, lineno);
            continue;
        }
        if (n < 4) strcpy(e->opts, "rw");
        if (k++ == i) { fclose(f); return 1; }
    }
    fclose(f);
    return 0;
}

/* the entry whose device or directory is name */
static int fstab_find(const char *name, struct ent *e)
{
    for (int i = 0; fstab_at(i, e); i++)
        if (!strcmp(e->dev, name) || !strcmp(e->dir, name)) return 1;
    return 0;
}

/* is something mounted on dir (from /proc/mounts)? */
static int mounted(const char *dir)
{
    FILE *f = fopen("/proc/mounts", "r");
    char ln[256], dev[64], d[128];
    int yes = 0;
    if (!f) return 0;
    while (fgets(ln, sizeof ln, f))
        if (sscanf(ln, "%63s %127s", dev, d) == 2 && !strcmp(d, dir)) yes = 1;
    fclose(f);
    return yes;
}

static int do_mount(const char *dev, const char *dir, int ro)
{
    if (dir[0] != '/') { fprintf(stderr, "mount: %s: the directory must be an absolute path\n", dir); return 1; }
    if (mount(dev, dir, ro ? MNT_RDONLY : 0) < 0) {
        int e = errno;
        fprintf(stderr, "mount: %s on %s: %s\n", dev, dir, strerror(e));
        if (e == EUCLEAN) fprintf(stderr, "mount: run fsck -y %s first, or mount it with -r\n", dev);
        if (e == EINVAL) fprintf(stderr, "mount: %s holds no TFS (newfs makes one)\n", dev);
        return 1;
    }
    return 0;
}

/* fsck -p DEV: 0 clean or repaired, else what fsck said */
static int check(const char *dev)
{
    pid_t pid = fork();
    if (pid == 0) {
        execl("/sbin/fsck", "fsck", "-p", dev, (char *)0);
        execl("/bin/fsck", "fsck", "-p", dev, (char *)0);
        _exit(8);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) < 0) return 8;
    int r = WIFEXITED(st) ? WEXITSTATUS(st) : 8;
    return r <= 1 ? 0 : r;
}

static int mount_all(void)
{
    struct ent e;
    int fail = 0;
    for (int i = 0; fstab_at(i, &e); i++) {
        if (strcmp(e.type, "tfs") || !strcmp(e.dir, "/") || has_opt(e.opts, "noauto") || mounted(e.dir)) continue;
        if (e.pass > 0 && check(e.dev) != 0) {
            fprintf(stderr, "mount: %s has errors fsck -p did not repair; %s is not mounted (fsck -y %s)\n",
                    e.dev, e.dir, e.dev);
            fail = 1;
            continue;
        }
        if (do_mount(e.dev, e.dir, has_opt(e.opts, "ro"))) fail = 1;
    }
    return fail;
}

static int do_umount(const char *name, int force)
{
    struct ent e;
    const char *dir = name;
    if (name[0] != '/' || !strncmp(name, "/dev/", 5)) {
        if (!fstab_find(name, &e)) {          /* a device: where /proc/mounts has it */
            FILE *f = fopen("/proc/mounts", "r");
            char ln[256], dev[64];
            static char d[128];
            dir = 0;
            while (f && fgets(ln, sizeof ln, f))
                if (sscanf(ln, "%63s %127s", dev, d) == 2 && !strcmp(dev, name)) dir = d;
            if (f) fclose(f);
            if (!dir) { fprintf(stderr, "umount: %s is not mounted\n", name); return 1; }
        } else dir = e.dir;
    }
    if (!strcmp(dir, "/")) {
        if (remount("/", 1) < 0) { perror("umount: / read-only"); return 1; }
        return 0;
    }
    if (unmount(dir, force ? MNT_FORCE : 0) < 0) {
        int e2 = errno;
        fprintf(stderr, "umount: %s: %s\n", dir, e2 == EBUSY ? "busy (a process works in it or has a file open)" :
                                                    e2 == EINVAL ? "not a mount point" : strerror(e2));
        return 1;
    }
    return 0;
}

static int umount_all(void)
{
    char dirs[16][128];
    int n = 0, fail = 0;
    FILE *f = fopen("/proc/mounts", "r");
    char ln[256], dev[64], d[128], type[32];
    while (f && fgets(ln, sizeof ln, f))
        if (sscanf(ln, "%63s %127s %31s", dev, d, type) == 3 && !strcmp(type, "tfs") && strcmp(d, "/") && n < 16)
            strcpy(dirs[n++], d);
    if (f) fclose(f);
    while (n-- > 0) if (do_umount(dirs[n], 0)) fail = 1;   /* the last mounted first */
    return fail;
}

static int usage(int um)
{
    if (um) fprintf(stderr, "usage: umount [-f] DIR|DEV | umount -a\n");
    else fprintf(stderr, "usage: mount [-r] [-o OPTS] [DEV] DIR | mount -a | mount -o remount,ro|rw DIR\n");
    return 2;
}

int main(int argc, char **argv)
{
    char *name = strrchr(argv[0], '/');
    name = name ? name + 1 : argv[0];
    int um = !strcmp(name, "umount");
    int ro = 0, all = 0, force = 0, remnt = 0, rw = 0, c;
    char *opts = "";
    while ((c = getopt(argc, argv, um ? "af" : "aro:t:")) != -1) {
        if (c == 'a') all = 1;
        else if (c == 'f') force = 1;
        else if (c == 'r') ro = 1;
        else if (c == 'o') opts = optarg;
        else if (c == 't') { if (strcmp(optarg, "tfs")) { fprintf(stderr, "mount: only tfs is mounted\n"); return 1; } }
        else return usage(um);
    }
    if (has_opt(opts, "ro")) ro = 1;
    if (has_opt(opts, "rw")) rw = 1;
    if (has_opt(opts, "remount")) remnt = 1;
    int rest = argc - optind;
    if (um) {
        if (all) return rest ? usage(1) : umount_all();
        return rest == 1 ? do_umount(argv[optind], force) : usage(1);
    }
    if (all) return rest ? usage(0) : mount_all();
    if (remnt) {
        if (rest != 1 || ro == rw) return usage(0);
        if (remount(argv[optind], ro) < 0) {
            fprintf(stderr, "mount: %s: %s\n", argv[optind], errno == EINVAL ? "not a mount point" : strerror(errno));
            return 1;
        }
        return 0;
    }
    if (rest == 0 && !opts[0] && !ro) return list();
    if (rest == 1) {                          /* as fstab says */
        struct ent e;
        if (!fstab_find(argv[optind], &e)) { fprintf(stderr, "mount: %s is not in %s\n", argv[optind], FSTAB); return 1; }
        return do_mount(e.dev, e.dir, ro || has_opt(e.opts, "ro"));
    }
    if (rest == 2) return do_mount(argv[optind], argv[optind + 1], ro);
    return usage(0);
}
