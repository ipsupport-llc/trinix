/* calltest - system calls the manual pages found wrong or missing, for
 * the posix suite (tests/posix/run.sh): rename onto the same file and
 * into a directory without write permission, klog's append for root
 * only, flock(), chroot, named pipes and mknod (the waits of a named
 * pipe's open: fifotest.c), nice values and the scheduler's regard for
 * them, sync and fsync; names of up to NAME_MAX (255) characters.
 *
 *   calltest rename | klog | flock | chroot | fifo | nice | sync | names | all
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why".
 * It runs as root; the checks for other users fork a child that takes
 * uid 1000. */
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/klog.h>
#include <sys/resource.h>
#include <sys/sysmacros.h>
#include <sys/times.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <trinix.h>
#include <dirent.h>
#include <limits.h>

static char *what = "?";

static void fail(char *why)
{
    printf("%s FAILED: %s (errno %d)\n", what, why, errno);
    exit(1);
}

#define CHECK(c, why) do { if (!(c)) fail(why); } while (0)

/* how a child ended: the exit status, or 1000 + the signal */
static int child_end(int pid)
{
    int st;
    if (waitpid(pid, &st, 0) != pid) fail("waitpid");
    return WIFSIGNALED(st) ? 1000 + WTERMSIG(st) : WEXITSTATUS(st);
}

/* a child that must end with 0: else the step it stopped at */
static void child_ok(int pid, char *why)
{
    int r = child_end(pid);
    if (r) { printf("%s: the child stopped at step %d\n", what, r); fail(why); }
}

static void put(char *path, char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0, path);
    CHECK(write(fd, text, strlen(text)) == (long)strlen(text), "write");
    close(fd);
}

/* the file's text is want */
static int holds(char *path, char *want)
{
    char buf[128];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    long n = read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[n < 0 ? 0 : n] = 0;
    return !strcmp(buf, want);
}

static void t_rename(void)
{
    struct stat a, b;
    what = "rename";
    mkdir("/tmp/rn", 0777);
    chmod("/tmp/rn", 0777);
    put("/tmp/rn/f", "kept");
    CHECK(rename("/tmp/rn/f", "/tmp/rn/f") == 0, "rename(f, f)");
    CHECK(holds("/tmp/rn/f", "kept"), "f lost after rename(f, f)");
    CHECK(rename("/tmp/rn/f", "/tmp/rn/./f") == 0 && holds("/tmp/rn/f", "kept"), "rename(f, ./f)");
    CHECK(link("/tmp/rn/f", "/tmp/rn/g") == 0, "link");
    CHECK(rename("/tmp/rn/f", "/tmp/rn/g") == 0, "rename onto a link of the same file");
    CHECK(stat("/tmp/rn/f", &a) == 0 && stat("/tmp/rn/g", &b) == 0, "both names stay");
    CHECK(a.st_ino == b.st_ino && a.st_nlink == 2, "the same file, two links");
    mkdir("/tmp/rn/d", 0755);
    CHECK(rename("/tmp/rn/d", "/tmp/rn/d") == 0, "rename(dir, dir)");
    CHECK(stat("/tmp/rn/d", &a) == 0 && S_ISDIR(a.st_mode), "dir lost");
    /* another user: write on the source directory, none on the target's */
    mkdir("/tmp/rn/ro", 0755);
    put("/tmp/rn/ro/old", "old");
    chown("/tmp/rn/f", 1000, 1000);
    int pid = fork();
    if (pid == 0) {
        if (setuid(1000) < 0) _exit(10);
        if (rename("/tmp/rn/f", "/tmp/rn/ro/new") == 0) _exit(11);
        if (errno != EACCES) _exit(12);
        if (rename("/tmp/rn/f", "/tmp/rn/ro/old") == 0) _exit(13);
        if (errno != EACCES) _exit(14);
        if (rename("/tmp/rn/f", "/tmp/rn/h") < 0) _exit(15);
        _exit(0);
    }
    child_ok(pid, "the other user's renames (11, 13: into a directory without write permission)");
    CHECK(access("/tmp/rn/ro/new", F_OK) < 0 && holds("/tmp/rn/ro/old", "old"), "the target directory changed");
    CHECK(holds("/tmp/rn/h", "kept"), "the permitted rename");
    printf("%s ok\n", what);
}

/* /proc/kmsg holds s */
static int kmsg_has(char *s)
{
    static char buf[16384];
    int fd = open("/proc/kmsg", O_RDONLY);
    long n = 0, k;
    if (fd < 0) return 0;
    while (n < (long)sizeof buf - 1 && (k = read(fd, buf + n, sizeof buf - 1 - n)) > 0) n += k;
    close(fd);
    buf[n] = 0;
    return strstr(buf, s) != 0;
}

static void t_klog(void)
{
    what = "klog";
    CHECK(klogctl(KLOG_APPEND, "calltest: from root", 19) == 0, "root's append");
    CHECK(kmsg_has("calltest: from root"), "root's line not in /proc/kmsg");
    int pid = fork();
    if (pid == 0) {
        if (setuid(1000) < 0) _exit(10);
        if (klogctl(KLOG_APPEND, "calltest: from a user", 21) == 0) _exit(11);
        _exit(errno == EPERM ? 0 : 12);
    }
    child_ok(pid, "a user's append not refused with EPERM");
    CHECK(!kmsg_has("calltest: from a user"), "a user's line in the kernel log");
    printf("%s ok\n", what);
}

static void t_flock(void)
{
    char *f = "/tmp/flk";
    int p[2];
    char c;
    what = "flock";
    put(f, "x");
    int a = open(f, O_RDONLY), b = open(f, O_RDONLY);
    CHECK(a >= 0 && b >= 0, "open");
    CHECK(flock(a, LOCK_EX) == 0, "LOCK_EX on a read-only descriptor");
    CHECK(flock(b, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK, "a second open file got LOCK_EX");
    CHECK(flock(b, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK, "a second open file got LOCK_SH");
    int d = dup(a);
    CHECK(flock(d, LOCK_EX | LOCK_NB) == 0, "a dup shares the lock");
    CHECK(pipe(p) == 0, "pipe");
    int pid = fork();
    if (pid == 0) {                     /* the inherited open file has the lock; a new one waits */
        struct flock fl = { F_WRLCK, SEEK_SET, 0, 0, 0 };
        close(p[1]);
        if (flock(a, LOCK_EX | LOCK_NB) < 0) _exit(10);
        int e = open(f, O_RDWR);
        if (flock(e, LOCK_EX | LOCK_NB) == 0) _exit(11);
        if (fcntl(e, F_GETLK, &fl) < 0 || fl.l_type != F_UNLCK) _exit(14);   /* record locks are apart */
        fl.l_type = F_WRLCK;
        if (fcntl(e, F_SETLK, &fl) < 0) _exit(15);
        close(a);
        close(d);
        if (read(p[0], &c, 1) != 1) _exit(12);    /* the parent let its copies go */
        if (flock(e, LOCK_EX) < 0) _exit(13);     /* waits for the last close */
        _exit(0);
    }
    close(p[0]);
    close(d);
    write(p[1], "g", 1);
    close(a);                           /* the last descriptor of the open file: the lock goes */
    child_ok(pid, "the child's locks");
    CHECK(flock(b, LOCK_SH | LOCK_NB) == 0, "LOCK_SH after the holder closed");
    int s = open(f, O_RDONLY);
    CHECK(flock(s, LOCK_SH | LOCK_NB) == 0, "two shared locks");
    CHECK(flock(s, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK, "exclusive over another's shared");
    CHECK(flock(b, LOCK_UN) == 0 && flock(s, LOCK_EX | LOCK_NB) == 0, "LOCK_UN, then LOCK_EX");
    CHECK(flock(b, 0) < 0 && errno == EINVAL, "op 0 not EINVAL");
    CHECK(pipe(p) == 0 && flock(p[0], LOCK_EX) < 0 && errno == EINVAL, "flock on a pipe");
    close(s);
    close(b);
    unlink(f);
    printf("%s ok\n", what);
}

static void t_chroot(void)
{
    char cwd[256];
    struct stat a, b;
    what = "chroot";
    mkdir("/tmp/jail", 0755);
    mkdir("/tmp/jail/etc", 0755);
    put("/tmp/jail/etc/marker", "jail");
    unlink("/tmp/jail/l");
    symlink("/etc/marker", "/tmp/jail/l");
    CHECK(chroot("/tmp/jail/etc/marker") < 0 && errno == ENOTDIR, "chroot to a file");
    int pid = fork();
    if (pid == 0) {
        if (setuid(1000) < 0) _exit(10);
        _exit(chroot("/tmp/jail") < 0 && errno == EPERM ? 0 : 11);
    }
    child_ok(pid, "chroot by a user not EPERM");
    pid = fork();
    if (pid == 0) {
        if (chdir("/tmp/jail/etc") < 0 || chroot("/tmp/jail") < 0) _exit(10);
        if (!getcwd(cwd, sizeof cwd) || strcmp(cwd, "/etc")) _exit(11);      /* the cwd stays */
        if (!holds("marker", "jail") || !holds("/etc/marker", "jail")) _exit(12);
        if (!holds("/../../etc/marker", "jail") || !holds("/l", "jail")) _exit(13);
        if (chdir("/") < 0 || chdir("..") < 0 || !getcwd(cwd, sizeof cwd) || strcmp(cwd, "/")) _exit(14);
        if (stat("/", &a) < 0 || stat("/..", &b) < 0 || a.st_ino != b.st_ino) _exit(15);
        if (access("/tmp", F_OK) == 0 || access("/bin", F_OK) == 0) _exit(16);
        int g = fork();                 /* a child keeps the root */
        if (g == 0) _exit(holds("/etc/marker", "jail") ? 0 : 1);
        int st;
        if (waitpid(g, &st, 0) != g || !WIFEXITED(st) || WEXITSTATUS(st)) _exit(17);
        _exit(0);
    }
    child_ok(pid, "inside the new root");
    /* the new root named through a symbolic link, or the cwd reached
     * through one: getcwd still drops the part up to the root */
    unlink("/tmp/jl");
    symlink("/tmp/jail", "/tmp/jl");
    for (int k = 0; k < 2; k++) {
        pid = fork();
        if (pid == 0) {
            if (chdir(k ? "/tmp/jl/etc" : "/tmp/jail/etc") < 0 || chroot(k ? "/tmp/jail" : "/tmp/jl") < 0) _exit(10);
            _exit(getcwd(cwd, sizeof cwd) && !strcmp(cwd, "/etc") ? 0 : 11);
        }
        child_ok(pid, k ? "cwd through a symlink: getcwd" : "chroot through a symlink: getcwd");
    }
    unlink("/tmp/jl");
    struct stat ta, tb;
    if (stat("/system/A", &ta) == 0 && stat("/usr", &tb) == 0) {   /* a disk with the base trees */
        pid = fork();
        if (pid == 0) {                 /* .. of the base tree is / only from the real root */
            if (chroot("/system") < 0) _exit(10);
            if (stat("/", &a) < 0 || stat("/A/..", &b) < 0 || a.st_ino != b.st_ino) _exit(11);
            _exit(access("/A/../bin", F_OK) == 0 ? 12 : 0);
        }
        child_ok(pid, "out of a root at /system through A/..");
    }
    CHECK(access("/tmp/jail/etc/marker", F_OK) == 0 && access("/etc/marker", F_OK) < 0, "the parent's root changed");
    printf("%s ok\n", what);
}

static void t_fifo(void)
{
    char *f = "/tmp/ff", buf[4096];
    struct stat st;
    what = "fifo";
    unlink(f);
    CHECK(mkfifo(f, 0666) == 0, "mkfifo");
    CHECK(stat(f, &st) == 0 && S_ISFIFO(st.st_mode) && (st.st_mode & 0777) == 0644, "stat: a FIFO, mode less umask");
    CHECK(mkfifo(f, 0666) < 0 && errno == EEXIST, "mkfifo again");
    CHECK(open(f, O_WRONLY | O_NONBLOCK) < 0 && errno == ENXIO, "write-only, nonblocking, no reader");
    int r = open(f, O_RDONLY | O_NONBLOCK);
    CHECK(r >= 0 && read(r, buf, 10) == 0, "nonblocking reader with no writer");
    CHECK(fstat(r, &st) == 0 && S_ISFIFO(st.st_mode), "fstat");
    CHECK(lseek(r, 0, SEEK_SET) < 0 && errno == ESPIPE, "lseek");
    close(r);
    /* the waits of open, both orders, signals: fifotest */
    CHECK(mknod("/tmp/ff2", S_IFIFO | 0600, 0) == 0 && stat("/tmp/ff2", &st) == 0 && S_ISFIFO(st.st_mode), "mknod S_IFIFO");
    CHECK(mknod("/tmp/ff3", S_IFREG | 0600, 0) < 0 && errno == EINVAL, "mknod S_IFREG not EINVAL");
    CHECK(mknod("/tmp/ff3", S_IFBLK | 0600, makedev(5, 0)) < 0 && errno == EINVAL, "mknod S_IFBLK not EINVAL");
    unlink("/tmp/nul");
    CHECK(mknod("/tmp/nul", S_IFCHR | 0666, makedev(2, 0)) == 0, "mknod S_IFCHR by root");
    CHECK(stat("/tmp/nul", &st) == 0 && S_ISCHR(st.st_mode), "a device");
    int z = open("/tmp/nul", O_RDWR);
    CHECK(z >= 0 && write(z, "gone", 4) == 4 && read(z, buf, 4) == 0, "the new node is /dev/null");
    close(z);
    int pid = fork();
    if (pid == 0) {
        if (setuid(1000) < 0) _exit(10);
        if (mknod("/tmp/nul2", S_IFCHR | 0666, makedev(2, 0)) == 0 || errno != EPERM) _exit(11);
        _exit(mkfifo("/tmp/ff4", 0600) == 0 ? 0 : 12);
    }
    child_ok(pid, "a user's mknod: EPERM for a device, a FIFO allowed");
    unlink("/tmp/ff4");
    unlink("/tmp/nul");
    unlink("/tmp/ff2");
    unlink(f);
    printf("%s ok\n", what);
}

/* spin until the end time (uptime, ms); report which spinner it was
 * and the ticks it ran */
static void spinner(int out, int i, long until, int niceval)
{
    struct tms t;
    long k = 0, v[2];
    if (niceval) setpriority(PRIO_PROCESS, 0, niceval);
    while (uptime() < until) k++;
    times(&t);
    v[0] = i;
    v[1] = t.tms_utime;
    write(out, (char *)v, sizeof v);
    _exit(k > 0 ? 0 : 1);
}

/* sync, fsync and fdatasync: each one a flush of the disk (the suite
 * counts them in the emulator's $TRIVM_FLUSH_LOG); the errors */
static void t_sync(void)
{
    int p[2];
    what = "sync";
    put("/tmp/sy", "data");
    int fd = open("/tmp/sy", O_RDWR);
    CHECK(fd >= 0 && fsync(fd) == 0, "fsync of a file");
    CHECK(fdatasync(fd) == 0, "fdatasync");
    close(fd);
    sync();
    CHECK(fsync(fd) < 0 && errno == EBADF, "fsync of a closed descriptor: not EBADF");
    CHECK(fsync(-1) < 0 && errno == EBADF, "fsync(-1): not EBADF");
    CHECK(pipe(p) == 0, "pipe");
    CHECK(fsync(p[0]) < 0 && errno == EINVAL, "fsync of a pipe: not EINVAL");
    close(p[0]);
    close(p[1]);
    unlink("/tmp/sy");
    printf("%s ok\n", what);
}

static void t_nice(void)
{
    what = "nice";
    errno = 0;
    CHECK(getpriority(PRIO_PROCESS, 0) == 0 && errno == 0, "a nice value other than 0 at the start");
    CHECK(nice(5) == 5 && getpriority(PRIO_PROCESS, 0) == 5, "nice(5)");
    CHECK(nice(-1) == 4, "root lowers its nice value");
    CHECK(setpriority(PRIO_PROCESS, getpid(), 30) == 0 && getpriority(PRIO_PROCESS, 0) == 19, "30 is 19");
    CHECK(setpriority(PRIO_PROCESS, 0, -1) == 0 && getpriority(PRIO_PROCESS, 0) == -1, "-1");
    errno = 0;
    CHECK(getpriority(PRIO_PGRP, 0) == -1 && errno == 0, "PRIO_PGRP: the lowest of the group");
    CHECK(getpriority(9, 0) < 0 && errno == EINVAL, "which 9");
    CHECK(getpriority(PRIO_PROCESS, 1594322) < 0 && errno == ESRCH, "no such process");
    CHECK(setpriority(PRIO_PROCESS, 0, 3) == 0, "back to 3");
    int pid = fork();
    if (pid == 0) {
        if (getpriority(PRIO_PROCESS, 0) != 3) _exit(10);        /* inherited */
        if (setuid(1000) < 0) _exit(11);
        if (nice(-1) != -1 || errno != EPERM) _exit(12);        /* lowering it is root's */
        if (nice(2) != 5) _exit(13);
        if (setpriority(PRIO_PROCESS, 1, 10) == 0 || errno != EPERM) _exit(14);   /* init is root's */
        if (setpriority(PRIO_USER, 0, 6) < 0 || getpriority(PRIO_USER, 0) != 6) _exit(15);
        _exit(0);
    }
    child_ok(pid, "nice values of a user");
    CHECK(setpriority(PRIO_PROCESS, 0, 0) == 0, "back to 0");
    /* the scheduler: one spinner more than harts, the extra one at nice
     * 19; it gets far fewer ticks than every other */
    int n = (int)sysconf(_SC_NPROCESSORS_ONLN) + 1, p[2], pids[9];
    long ticks[9], until = uptime() + 6000;     /* 6 s: long enough to move them all across the harts */
    if (n > 9) n = 9;
    CHECK(pipe(p) == 0, "pipe");
    for (int i = 0; i < n; i++) {
        int c = fork();
        CHECK(c >= 0, "fork");
        if (c == 0) {
            int o = dup(p[1]);
            close(p[0]);
            spinner(o, i, until, i == 0 ? 19 : 0);
        }
        pids[i] = c;
    }
    close(p[1]);
    for (int i = 0; i < n; i++) CHECK(child_end(pids[i]) == 0, "a spinner");
    for (int i = 0; i < n; i++) {
        long v[2];
        CHECK(read(p[0], (char *)v, sizeof v) == sizeof v && v[0] >= 0 && v[0] < n, "a spinner's ticks");
        ticks[v[0]] = v[1];
    }
    close(p[0]);
    long mean = 0;                          /* of those at nice 0: a hart the host starves pulls one down */
    for (int i = 1; i < n; i++) mean += ticks[i];
    mean /= n - 1;
    printf("nice: %d spinners; ticks at nice 19: %ld, the mean at nice 0: %ld\n", n, ticks[0], mean);
    if (!(mean > 0 && ticks[0] * 2 < mean)) {
        static char why[96];
        snprintf(why, sizeof why, "the spinner at nice 19 got as much as the others (%ld ticks against a mean of %ld)", ticks[0], mean);
        fail(why);
    }
    printf("%s ok\n", what);
}

/* names: a file, a directory and a link of NAME_MAX characters, made,
 * listed whole by readdir, renamed, stat'd through a path of several
 * long components, removed; NAME_MAX + 1 is ENAMETOOLONG */
static int listed(char *dir, char *name)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    CHECK(d != 0, "opendir");
    while ((e = readdir(d)) != 0) if (!strcmp(e->d_name, name)) n++;
    closedir(d);
    return n;
}

static void t_names(void)
{
    char a[NAME_MAX + 2], b[NAME_MAX + 2], p[4 * (NAME_MAX + 2)], q[4 * (NAME_MAX + 2)];
    struct stat st;
    what = "names";
    CHECK(NAME_MAX == 255 && pathconf("/tmp", _PC_NAME_MAX) == 255, "NAME_MAX is not 255");
    for (int i = 0; i < NAME_MAX; i++) { a[i] = 'a' + i % 26; b[i] = 'z' - i % 26; }
    a[NAME_MAX] = b[NAME_MAX] = 0;
    mkdir("/tmp/nm", 0755);
    snprintf(p, sizeof p, "/tmp/nm/%s", a);
    put(p, "long\n");
    CHECK(listed("/tmp/nm", a) == 1, "readdir does not give the whole name");
    snprintf(q, sizeof q, "/tmp/nm/%s", b);
    CHECK(rename(p, q) == 0, "rename to another long name");
    CHECK(listed("/tmp/nm", a) == 0 && listed("/tmp/nm", b) == 1, "the old name stays after rename");
    CHECK(link(q, p) == 0 && stat(p, &st) == 0 && st.st_nlink == 2, "link of a long name");
    CHECK(unlink(p) == 0 && unlink(q) == 0 && listed("/tmp/nm", b) == 0, "unlink of a long name");
    snprintf(p, sizeof p, "/tmp/nm/%s", a);                  /* directories, nested */
    CHECK(mkdir(p, 0755) == 0, "mkdir of a long name");
    snprintf(q, sizeof q, "%s/%.200s", p, b);
    CHECK(mkdir(q, 0755) == 0, "mkdir inside it");
    CHECK(chdir(q) == 0 && stat("..", &st) == 0 && S_ISDIR(st.st_mode), "chdir through long names");
    CHECK(chdir("/") == 0 && rmdir(q) == 0 && rmdir(p) == 0, "rmdir of long names");
    a[NAME_MAX] = 'x';                                       /* one too many */
    a[NAME_MAX + 1] = 0;
    snprintf(p, sizeof p, "/tmp/nm/%s", a);
    errno = 0;
    CHECK(open(p, O_WRONLY | O_CREAT, 0644) < 0 && errno == ENAMETOOLONG, "256 characters are not ENAMETOOLONG");
    CHECK(rmdir("/tmp/nm") == 0, "rmdir /tmp/nm");
    printf("names ok\n");
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    setvbuf(stdout, 0, _IONBF, 0);
    umask(022);
    if (all || !strcmp(c, "rename")) t_rename();
    if (all || !strcmp(c, "klog")) t_klog();
    if (all || !strcmp(c, "flock")) t_flock();
    if (all || !strcmp(c, "chroot")) t_chroot();
    if (all || !strcmp(c, "fifo")) t_fifo();
    if (all || !strcmp(c, "nice")) t_nice();
    if (all || !strcmp(c, "sync")) t_sync();
    if (all || !strcmp(c, "names")) t_names();
    return 0;
}
