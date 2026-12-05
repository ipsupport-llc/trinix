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
 * Login records (<utmpx.h>, docs/OS.md "Login records"): at boot init
 * empties /var/run/utmpx, leaving one BOOT_TIME record; login writes
 * the console's USER_PROCESS record, and when that session ends init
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

static volatile int want = -1;         /* a request can arrive during boot */
static int level = -1, rc_done, booted;
static volatile int session;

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
    if (session > 0) kill(session, SIGKILL);  /* end the current session */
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
    utx_boot();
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
            kill_all();
            level = want;
        }
        lv[0] = (char)('0' + level);
        lv[1] = 0;
        if (level == 1) say("init: single-user mode (init 3 for multi-user)\n");
        sysctl_write("kernel/runlevel", lv);
        if (level == 3 && !rc_done && access("/etc/rc.net", R_OK) == 0) {
            char *av[] = { "/bin/sh", "/etc/rc.net", 0 };   /* the network, before /etc/rc */
            run(av);
        }
        if (level == 3 && !rc_done && access("/pkg/db/pkg.sqlite", R_OK) == 0 && access("/bin/pkg", X_OK) == 0) {
            char *av[] = { "/bin/pkg", "boot", 0 };   /* /pkg/bin: the running release's packages (docs/PKG.md) */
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
        long t0 = uptime();
        int pid = fork();
        if (pid < 0) { msleep(1000); continue; }
        if (pid == 0) {
            char *av[2];
            signal(SIGTERM, SIG_DFL);
            signal(SIGHUP, SIG_DFL);
            signal(SIGUSR1, SIG_DFL);
            signal(SIGUSR2, SIG_DFL);
            av[1] = 0;
            if (level == 3) {
                av[0] = "login";
                execv("/sbin/login", av);
            }
            av[0] = "-sh";                    /* single-user, or no login */
            chdir("/root");
            execv("/bin/sh", av);
            fprintf(stderr, "init: cannot run /bin/sh\n");
            _exit(127);
        }
        session = pid;
        if (want >= 0 && want != level) kill(pid, SIGKILL);
        for (;;) {
            int st, w = wait(&st);
            if (w == pid || w < 0) break;
        }
        session = 0;
        utx_dead(pid);
        if ((want < 0 || want == level) && uptime() - t0 < 1000) msleep(1000);   /* don't spin on a broken sh */
    }
}
