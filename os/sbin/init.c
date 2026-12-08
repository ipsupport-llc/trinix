/* init - process 1: boot, runlevels, orderly shutdown.
 *
 * Boot. The kernel mounts / read-only. If it was not cleanly unmounted
 * init runs `fsck -p`: after a repair it reboots, and when fsck cannot
 * repair it stays in single-user mode with / read-only. Otherwise it
 * remounts / read-write and enters the runlevel: 1 when the boot
 * arguments say "single" (trivm -B single, ./trinix.sh --single), else 3.
 *
 * Runlevels:  1  single-user: a root shell on the console, no login
 *             3  multi-user: /etc/rc.net, the services, /etc/rc once, then login on the console
 *             0  halt        6  reboot
 * `init N` (or telinit N) asks process 1 to switch, with a signal:
 * SIGTERM 1, SIGHUP 3, SIGUSR1 0, SIGUSR2 6. halt, poweroff, reboot and
 * shutdown do the same. Leaving a runlevel ends its session; halt and
 * reboot stop the services (`service -A stop`), run /etc/rc.shutdown,
 * send SIGTERM to every process, then SIGKILL to what is left, and the
 * kernel marks the disk clean.
 *
 * Services (docs/OS.md "Services"): after /etc/rc.net init runs
 * `service -A start`, which starts what /etc/rc.conf enables from
 * /etc/rc.d.
 *
 * A good start: when the first session is about to begin (after
 * /etc/rc.net and /etc/rc in level 3, at once in level 1) init writes
 * kernel.bootok = 1. A kernel installed by kinstall is on trial until
 * then; the BIOS falls back to the previous one after a few boots that
 * never got this far (docs/OS.md "Boot").
 *
 * Terminals: in level 3 init starts a login on each terminal that
 * /etc/ttys names "on" (/etc/defaults/ttys when there is no /etc/ttys;
 * the console alone when neither is there), and starts it again when it
 * ends. A line is "name command type status": /dev/name, what runs
 * there (quoted when it has spaces), TERM, on or off. A terminal other
 * than the console gets its own session (setsid, then the open makes it
 * the controlling terminal); one that cannot be opened because the
 * machine has no such device (a screen terminal without a screen) is
 * left alone. Level 1 is a shell on the console only.
 *
 * Device nodes: at boot init makes the nodes of /dev that a system
 * installed by an older release lacks (an update brings no new nodes).
 *
 * Login records (<utmpx.h>, docs/OS.md "Login records"): at boot init
 * empties /var/run/utmpx, leaving one BOOT_TIME record; login writes
 * each terminal's USER_PROCESS record, and when that session ends init
 * marks it DEAD_PROCESS.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <syslog.h>
#include <sys/mount.h>
#include <sys/time.h>
#include <utmpx.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

static volatile int want = -1;         /* a request can arrive during boot */
static int level = -1, rc_done, booted;

#define NLINES 16
static struct line {
    char name[32], cmd[128], type[32];
    int pid;                           /* its session, 0 when none runs */
    int gone;                          /* no such device here: not started again */
    long started, retry;               /* uptime of the last start; not before retry */
} lines[NLINES];
static int nlines, lines_level = -1;     /* the level the lines are for */

static void say(char *msg)
{
    write(1, msg, strlen(msg));
}

static void sysctl_read(char *name, char *buf, long n)
{
    char path[128];
    snprintf(path, sizeof path, "/proc/sys/%s", name);
    buf[0] = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    long k = read(fd, buf, n - 1);
    close(fd);
    buf[k > 0 ? k : 0] = 0;
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
}

static void sysctl_write(char *name, char *val)
{
    char path[128];
    snprintf(path, sizeof path, "/proc/sys/%s", name);
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    write(fd, val, strlen(val));
    close(fd);
}

/* run argv and wait for it (reaping anything else that exits) */
static int run(char **argv)
{
    int pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execv(argv[0], argv);
        _exit(127);
    }
    for (;;) {
        int st, w = wait(&st);
        if (w == pid) return st;
        if (w < 0) return -1;
    }
}

static void on_signal(int sig)
{
    int n = sig == SIGTERM ? 1 : sig == SIGHUP ? 3 : sig == SIGUSR1 ? 0 : 6;
    if (n == level) return;
    want = n;
    for (int i = 0; i < nlines; i++)          /* end the sessions */
        if (lines[i].pid > 0) kill(lines[i].pid, SIGKILL);
}

/* SIGTERM to everyone (SIGCONT: a stopped process takes it too), a
 * grace period, then SIGKILL */
static void kill_all(void)
{
    kill(-1, SIGTERM);
    kill(-1, SIGCONT);
    for (int i = 0; i < 30 && kill(-1, 0) == 0; i++) {
        int st;
        while (waitpid(-1, &st, WNOHANG) > 0) ;
        msleep(100);
    }
    kill(-1, SIGKILL);
    int st;
    while (waitpid(-1, &st, WNOHANG) > 0) ;
}

static void shutdown_now(int lvl)
{
    char code[16];
    openlog("init", LOG_PID | LOG_CONS, LOG_DAEMON);
    syslog(LOG_INFO, lvl == 6 ? "rebooting" : "halting");
    if (access("/bin/service", X_OK) == 0) {
        char *av[] = { "/bin/service", "-A", "stop", 0 };
        run(av);
    }
    if (access("/etc/rc.shutdown", R_OK) == 0) {
        char *av[] = { "/bin/sh", "/etc/rc.shutdown", 0 };
        run(av);
    }
    kill_all();
    sysctl_read("kernel/poweroff_code", code, sizeof code);
    poweroff(lvl == 6 ? 254 : atoi(code));
    for (;;) pause();
}

/* login records: a new file at boot, a session's record dead after it */
static void utx_boot(void)
{
    struct utmpx u;
    unlink(_PATH_UTMPX);
    memset(&u, 0, sizeof u);
    u.ut_type = BOOT_TIME;
    gettimeofday(&u.ut_tv, 0);
    pututxline(&u);
    endutxent();
}

static void utx_dead(int pid)
{
    struct utmpx *r, u;
    setutxent();
    while ((r = getutxent()))
        if (r->ut_type == USER_PROCESS && r->ut_pid == pid) {
            u = *r;
            u.ut_type = DEAD_PROCESS;
            gettimeofday(&u.ut_tv, 0);
            pututxline(&u);
            break;
        }
    endutxent();
}

/* the nodes an older release's install did not make */
static void make_devices(void)
{
    static const struct { const char *path; int major, minor; } dev[] = {
        { "/dev/console", 1, 0 }, { "/dev/null", 2, 0 }, { "/dev/zero", 3, 0 },
        { "/dev/random", 4, 0 }, { "/dev/urandom", 4, 0 }, { "/dev/disk", 5, 0 },
        { "/dev/tty", 8, 0 }, { "/dev/bpf", 9, 0 }, { "/dev/mmcblk1p1", 10, 0 },
        { "/dev/sda", 12, 0 }, { "/dev/sdb", 12, 1 }, { "/dev/sdc", 12, 2 }, { "/dev/sdd", 12, 3 },
        { "/dev/sde", 12, 4 }, { "/dev/sdf", 12, 5 }, { "/dev/sdg", 12, 6 }, { "/dev/sdh", 12, 7 },
        { "/dev/ttyv0", 13, 0 }, { "/dev/ttyv1", 13, 1 }, { "/dev/ttyv2", 13, 2 }, { "/dev/ttyv3", 13, 3 },
    };
    struct stat st;
    char path[32];
    for (unsigned i = 0; i < sizeof dev / sizeof dev[0]; i++)
        if (stat(dev[i].path, &st) < 0) mknod((char *)dev[i].path, S_IFCHR | 0600, makedev(dev[i].major, dev[i].minor));
    for (int i = 0; i < 8; i++) {             /* pseudo-terminals */
        snprintf(path, sizeof path, "/dev/pty%d", i);
        if (stat(path, &st) < 0) mknod(path, S_IFCHR | 0666, makedev(6, i));
        snprintf(path, sizeof path, "/dev/pts/%d", i);
        if (stat(path, &st) < 0) mknod(path, S_IFCHR | 0666, makedev(7, i));
    }
    chmod("/dev/null", 0666);
}

/* one word of a ttys line: quoted (with spaces) or not; 0 at its end */
static char *word(char **p, char *out, long n)
{
    char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s || *s == '#' || *s == '\n') return 0;
    long k = 0;
    if (*s == '"') {
        for (s++; *s && *s != '"' && *s != '\n'; s++) if (k < n - 1) out[k++] = *s;
        if (*s == '"') s++;
    } else
        for (; *s && *s != ' ' && *s != '\t' && *s != '\n'; s++) if (k < n - 1) out[k++] = *s;
    out[k] = 0;
    *p = s;
    return out;
}

/* the terminals: /etc/ttys, /etc/defaults/ttys, else the console */
static void read_ttys(void)
{
    FILE *f = fopen("/etc/ttys", "r");
    if (!f) f = fopen("/etc/defaults/ttys", "r");
    nlines = 0;
    if (f) {
        char buf[256], status[16];
        while (fgets(buf, sizeof buf, f) && nlines < NLINES) {
            struct line *l = &lines[nlines];
            char *p = buf;
            memset(l, 0, sizeof *l);
            if (!word(&p, l->name, sizeof l->name) || !word(&p, l->cmd, sizeof l->cmd) ||
                !word(&p, l->type, sizeof l->type) || !word(&p, status, sizeof status)) continue;
            if (strcmp(status, "on") || strchr(l->name, '/')) continue;
            nlines++;
        }
        fclose(f);
    }
    if (nlines == 0) {
        memset(&lines[0], 0, sizeof lines[0]);
        strcpy(lines[0].name, "console");
        strcpy(lines[0].cmd, "/sbin/login");
        strcpy(lines[0].type, "xterm");
        nlines = 1;
    }
}

static void boot(void)
{
    char v[16], args[128];
    sysctl_read("fs/was_clean", v, sizeof v);
    sysctl_read("kernel/bootargs", args, sizeof args);
    level = strstr(args, "single") ? 1 : 3;
    if (v[0] != '1') {
        say("init: / was not cleanly unmounted; checking it\n");
        char *av[] = { "/sbin/fsck", "-p", 0 };
        int st = run(av);
        if (WEXITSTATUS(st) == 1) {
            say("init: the file system was repaired; rebooting\n");
            poweroff(254);
        }
        if (st != 0) {                         /* 4: errors left, 8: fsck failed */
            say("init: fsck could not repair the file system; single-user mode,\n"
                "      / stays read-only: run fsck -y, then reboot\n");
            level = 1;
            return;
        }
    }
    if (remount("/", 0) < 0) say("init: cannot remount / read-write\n");
    else make_devices();
    utx_boot();
}

/* a terminal's session: its own (but the console's), TERM, the command */
static void session_child(struct line *l)
{
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);
    if (strcmp(l->name, "console")) {
        char path[48];
        snprintf(path, sizeof path, "/dev/%s", l->name);
        setsid();
        int fd = open(path, O_RDWR);          /* the session's controlling terminal */
        if (fd < 0) _exit(errno == ENXIO || errno == ENOENT ? 126 : 1);
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2) close(fd);
    }
    setenv("TERM", l->type[0] ? l->type : "xterm", 1);
    if (!strcmp(l->cmd, "-sh")) {                 /* single-user, or no login */
        char *av[] = { "-sh", 0 };
        chdir("/root");
        execv("/bin/sh", av);
    } else {
        char *av[16], buf[128];
        int n = 0;
        strncpy(buf, l->cmd, sizeof buf - 1);
        buf[sizeof buf - 1] = 0;
        for (char *t = strtok(buf, " \t"); t && n < 15; t = strtok(0, " \t")) av[n++] = t;
        av[n] = 0;
        if (n) {
            char *slash = strrchr(av[0], '/');
            char *path = av[0];
            av[0] = slash ? slash + 1 : av[0];
            execv(path, av);
        }
    }
    fprintf(stderr, "init: %s: cannot run %s\n", l->name, l->cmd);
    _exit(127);
}

static void start_sessions(void)
{
    for (int i = 0; i < nlines; i++) {
        struct line *l = &lines[i];
        if (l->pid || l->gone || (want >= 0 && want != level) || uptime() < l->retry) continue;
        int pid = fork();
        if (pid < 0) { msleep(1000); return; }
        if (pid == 0) session_child(l);
        l->pid = pid;
        l->started = uptime();
    }
}

/* a terminal waits for its retry time: wait() must not block on it */
static int throttled(void)
{
    for (int i = 0; i < nlines; i++)
        if (!lines[i].pid && !lines[i].gone && lines[i].retry > uptime()) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    if (getpid() != 1) {                      /* init N / telinit N */
        static int sigs[] = { SIGUSR1, SIGTERM, SIGHUP, SIGHUP, SIGHUP, SIGHUP, SIGUSR2 };
        char *n = argc > 1 ? argv[1] : "";
        if (n[0] < '0' || n[0] > '6' || n[1]) {
            fprintf(stderr, "usage: init 0|1|3|6   (halt, single-user, multi-user, reboot)\n");
            return 2;
        }
        if (kill(1, sigs[n[0] - '0']) < 0) { perror("init"); return 1; }
        return 0;
    }
    if (open("/dev/console", O_RDWR) < 0) _exit(1);
    dup(0);
    dup(0);
    setenv("PATH", "/bin:/sbin:/usr/bin:/pkg/bin", 1);     /* packages after the base (docs/PKG.md) */
    setenv("HOME", "/root", 1);
    setenv("SHELL", "/bin/sh", 1);
    setenv("TERM", "xterm", 1);
    setenv("USER", "root", 1);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGUSR1, on_signal);
    signal(SIGUSR2, on_signal);
    boot();
    for (;;) {
        char lv[4];
        if (want >= 0 && want != level) {                  /* leave the runlevel */
            if (want == 0 || want == 6) shutdown_now(want);
            kill_all();                       /* the sessions too */
            level = want;
            lines_level = -1;
        }
        lv[0] = (char)('0' + level);
        lv[1] = 0;
        if (level == 1) say("init: single-user mode (init 3 for multi-user)\n");
        sysctl_write("kernel/runlevel", lv);
        if (level == 3 && !rc_done && access("/etc/rc.net", R_OK) == 0) {
            char *av[] = { "/bin/sh", "/etc/rc.net", 0 };   /* the network, before /etc/rc */
            run(av);
        }
        /* pkg boot: /pkg/bin for the running release's packages (docs/PKG.md),
         * and what a reboot did to a base update sysupdate left waiting, on a
         * disk without packages too */
        if (level == 3 && !rc_done && access("/bin/pkg", X_OK) == 0 &&
            (access("/pkg/db/pkg.sqlite", R_OK) == 0 || access("/var/db/sysupdate/pending", R_OK) == 0)) {
            char *av[] = { "/bin/pkg", "boot", 0 };
            run(av);
        }
        if (level == 3 && !rc_done && access("/bin/service", X_OK) == 0) {
            char *av[] = { "/bin/service", "-A", "start", 0 };   /* what rc.conf enables */
            run(av);
        }
        if (level == 3 && !rc_done && access("/etc/rc", R_OK) == 0) {
            char *av[] = { "/bin/sh", "/etc/rc", 0 };
            int st = run(av);
            rc_done = 1;
            openlog("init", LOG_PID | LOG_CONS, LOG_DAEMON);
            if (st) syslog(LOG_WARNING, "/etc/rc exited with status %d", WEXITSTATUS(st));
            else syslog(LOG_INFO, "/etc/rc done");
        }
        if (want >= 0 && want != level) continue;
        if (!booted) {                        /* the system is up: a good start */
            sysctl_write("kernel/bootok", "1");
            booted = 1;
        }
        if (lines_level != level) {           /* the terminals of this level */
            if (level == 1) {                 /* single-user: a shell on the console */
                nlines = 1;
                memset(&lines[0], 0, sizeof lines[0]);
                strcpy(lines[0].name, "console");
                strcpy(lines[0].cmd, "-sh");
            } else read_ttys();
            lines_level = level;
        }
        start_sessions();
        if (want >= 0 && want != level) continue;
        int st, w = throttled() ? waitpid(-1, &st, WNOHANG) : wait(&st);
        if (w == 0 || (w < 0 && errno != EINTR)) { msleep(100); continue; }
        for (int i = 0; i < nlines; i++)
            if (w > 0 && lines[i].pid == w) {
                lines[i].pid = 0;
                utx_dead(w);
                if (WIFEXITED(st) && WEXITSTATUS(st) == 126) lines[i].gone = 1;   /* no such terminal */
                else if (uptime() - lines[i].started < 1000) lines[i].retry = uptime() + 1000;   /* don't spin */
            }
    }
}
