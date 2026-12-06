/* jailtest - what a jail keeps from its root, for the jail suite
 * (tests/jail/run.sh; jail(2)). Run in a jail as root:
 *
 *   jailtest priv            the machine's things fail: devices, the
 *                            disk and console nodes the host made,
 *                            remount, modules, the kernel log, power,
 *                            limits and priority past the host's, raw
 *                            sockets (ICMP too), interfaces, jails,
 *                            another session's process group
 *   jailtest see             the host's processes are not there: kill,
 *                            getpgid, getsid, procinfo, /proc (whose
 *                            .. is the jail's /)
 *   jailtest escape          `..` from /, from a chroot inside, through
 *                            a link: still the jail's / (MARK there),
 *                            never the host's (/root/OUTSIDE)
 *   jailtest net inherit|disable   an AF_INET socket, or EAFNOSUPPORT
 *   jailtest pty             a terminal the host opened: EPERM
 *   jailtest procfs          /proc cannot be changed: chmod, chown,
 *                            mkdir, rename, link, truncate
 *   jailtest retained JID    (on the host) /proc descriptors opened
 *                            before entering jail JID: no sysctl write,
 *                            no kernel log read
 *   jailtest name            the hostname: the jail's
 *
 * and on the host: jailtest mkdev PATH MAJOR MINOR (a device node).
 * Each case prints "jail-<case> ok" when it holds, or "... FAILED: why". */
#include <sys/ioctl.h>
#include <sys/jail.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <net/if.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <trinix.h>

static char *what = "?";

static void fail(char *why)
{
    printf("jail-%s FAILED: %s (errno %d)\n", what, why, errno);
    exit(1);
}

static int here(char *f) { return access(f, F_OK) == 0; }

#define CHECK(c, why) do { if (!(c)) fail(why); } while (0)
#define DENIED(call, e, why) do { errno = 0; long _r = (long)(call); if (_r >= 0 || errno != (e)) fail(why); } while (0)


static void t_priv(void)
{
    what = "priv";
    char buf[64];
    struct jail j = { "/tmp", "nested", 0, 0, 1 };
    struct rlimit rl;
    CHECK(getuid() == 0, "not root");
    DENIED(mknod("/tmp/dev0", S_IFCHR | 0600, makedev(2, 0)), EPERM, "mknod of a device");
    DENIED(open("/dev/hostdisk", O_RDONLY), EPERM, "the disk");
    DENIED(open("/dev/hostconsole", O_WRONLY), EPERM, "the console");
    DENIED(remount("/", 1), EPERM, "remount");
    DENIED(modalloc(100), EPERM, "modalloc");
    strcpy(buf, "from a jail");
    DENIED(klogctl(KLOG_APPEND, buf, (int)strlen(buf)), EPERM, "a line in the kernel log");
    CHECK(!here("/proc/kmsg"), "the kernel log readable");
    DENIED(poweroff(0), EPERM, "power off");
    CHECK(getrlimit(RLIMIT_NOFILE, &rl) == 0, "getrlimit");
    rl.rlim_max = rl.rlim_max + 1000;
    DENIED(setrlimit(RLIMIT_NOFILE, &rl), EPERM, "a hard limit raised");
    DENIED(setpriority(PRIO_PROCESS, 0, -5), EACCES, "a priority raised");
    DENIED(socket(AF_INET, SOCK_RAW, 1), EPERM, "a raw socket");
    DENIED(socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP), EPERM, "an ICMP socket");
    DENIED(setpgid(0, 1), EPERM, "joining init's process group");
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(s >= 0, "a UDP socket");
    struct ifreq r;
    memset(&r, 0, sizeof r);
    strcpy(r.ifr_name, "lo");
    CHECK(ioctl(s, SIOCGIFFLAGS, &r) == 0, "SIOCGIFFLAGS");
    DENIED(ioctl(s, SIOCSIFFLAGS, &r), EPERM, "an interface's flags");
    close(s);
    DENIED(jail(&j), EPERM, "a jail in a jail");
    DENIED(jail_attach(1), EPERM, "jail_attach");
    DENIED(jail_remove(1), EPERM, "jail_remove");
    printf("jail-priv ok\n");
}

static void t_see(void)
{
    what = "see";
    struct procinfo pi;
    DENIED(kill(1, 0), ESRCH, "kill of init");
    DENIED(getpgid(1), ESRCH, "getpgid of init");
    DENIED(getsid(1), ESRCH, "getsid of init");
    int mine = 0;
    for (long i = 0; procinfo(i, &pi) == 0; i++) {
        if (pi.pid == 1) fail("procinfo shows init");
        if (pi.pid == getpid()) mine = 1;
    }
    CHECK(mine, "procinfo does not show this process");
    CHECK(here("/proc/self") && !here("/proc/1") && !here("/proc/sys"), "the jail's /proc shows the host's");
    CHECK(chdir("/proc/..") == 0 && here("MARK"), "/proc/.. is not the jail's /");
    printf("jail-see ok\n");
}

static void t_escape(void)
{
    what = "escape";
    CHECK(chdir("/") == 0 && here("MARK"), "no MARK at the jail's /");
    CHECK(chdir("../../..") == 0 && here("MARK"), "`..` left the jail's /");
    CHECK(!here("../root/OUTSIDE") && !here("/root/OUTSIDE"), "the host's /root");
    /* a chroot inside, the working directory left above it: `..` from there */
    mkdir("/tmp/inner", 0755);
    CHECK(chroot("/tmp/inner") == 0, "chroot inside");
    for (int i = 0; i < 6; i++) chdir("..");
    CHECK(here("MARK"), "`..` above the chroot did not stop at the jail's /");
    CHECK(!here("root/OUTSIDE"), "out of the jail past a chroot");
    printf("jail-escape ok\n");
}

static void t_link(void)
{
    what = "link";
    unlink("/tmp/up");
    CHECK(symlink("/../../../..", "/tmp/up") == 0, "symlink");
    CHECK(chdir("/tmp/up") == 0 && here("MARK") && !here("root/OUTSIDE"), "a link out of the jail");
    printf("jail-link ok\n");
}

static void t_procfs(void)
{
    what = "procfs";
    char p[64], q[64];
    sprintf(p, "/proc/%d", (int)getpid());
    DENIED(chmod("/proc", 0777), EPERM, "chmod of /proc");
    DENIED(chown("/proc", 5, 5), EPERM, "chown of /proc");
    DENIED(mkdir("/proc/x", 0755), EACCES, "mkdir in /proc");
    DENIED(rename(p, "/tmp/moved"), EACCES, "rename of a /proc directory");
    sprintf(q, "%s/status", p);
    DENIED(link(q, "/tmp/linked"), EPERM, "a link to a /proc file");
    DENIED(truncate(q, 0), EACCES, "truncate of a /proc file");
    CHECK(here(q), "its own /proc entry is gone");
    printf("jail-procfs ok\n");
}

/* on the host, as root: descriptors of /proc opened before entering
 * jail jid write and read nothing of the host's after */
static int t_retained(int jid)
{
    what = "retained";
    char buf[64];
    int w = open("/proc/sys/kernel/hostname", O_WRONLY), k = open("/proc/kmsg", O_RDONLY);
    CHECK(w >= 0 && k >= 0, "open on the host");
    CHECK(jail_attach(jid) == 0, "jail_attach");
    DENIED(write(w, "pwned\n", 6), EPERM, "a sysctl written from a jail");
    DENIED(read(k, buf, sizeof buf), EACCES, "the kernel log read from a jail");
    printf("jail-retained ok\n");
    return 0;
}

static void t_net(char *mode)
{
    what = "net";
    errno = 0;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (!strcmp(mode, "disable")) CHECK(s < 0 && errno == EAFNOSUPPORT, "ip4=disable: want EAFNOSUPPORT");
    else CHECK(s >= 0, "ip4=inherit: no socket");
    printf("jail-net %s ok\n", mode);
}

static void t_pty(void)
{
    what = "pty";
    int denied = 0;
    for (int i = 0; i < 8; i++) {
        char p[32];
        sprintf(p, "/dev/pts/%d", i);
        errno = 0;
        int fd = open(p, O_RDWR | O_NOCTTY);
        if (fd >= 0) { close(fd); fail("a terminal of the host opened"); }
        if (errno == EPERM) denied++;
    }
    CHECK(denied > 0, "no terminal of the host was in use");
    printf("jail-pty ok\n");
}

static void t_name(char *want)
{
    what = "name";
    char h[64];
    CHECK(gethostname(h, sizeof h) == 0 && !strcmp(h, want), "the hostname is not the jail's");
    printf("jail-name ok\n");
}

int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "mkdev") && argc == 5)
        return mknod(argv[2], S_IFCHR | 0666, makedev(atoi(argv[3]), atoi(argv[4]))) == 0 ? 0 : 1;
    if (!strcmp(c, "priv")) t_priv();
    else if (!strcmp(c, "see")) t_see();
    else if (!strcmp(c, "escape")) { t_link(); t_escape(); }   /* escape chroots: last */
    else if (!strcmp(c, "net") && argc == 3) t_net(argv[2]);
    else if (!strcmp(c, "pty")) t_pty();
    else if (!strcmp(c, "procfs")) t_procfs();
    else if (!strcmp(c, "retained") && argc == 3) return t_retained(atoi(argv[2]));
    else if (!strcmp(c, "name") && argc == 3) t_name(argv[2]);
    else {
        fprintf(stderr, "usage: jailtest priv | see | escape | net inherit|disable | pty | name HOST | mkdev PATH MAJ MIN\n");
        return 2;
    }
    return 0;
}
