/* service - run the service scripts in /etc/rc.d (docs/OS.md
 * "Services"), as BSD's service(8):
 *
 *   service NAME start|stop|restart|status|onestart|...
 *   service NAME enable|disable    set NAME_enable in /etc/rc.conf (sysrc)
 *   service -l                     the services
 *   service -e                     the enabled ones
 *   service -A start|stop          syslogd first, ntpdate next, then the other enabled services
 *                                  (stop: the running ones, in reverse);
 *                                  init runs these at boot and shutdown
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/wait.h>

#define RCD "/etc/rc.d"
#define MAXSVC 128

static char *names[MAXSVC];
static int nnames;

static int cmp(const void *a, const void *b) { return strcmp(*(char **)a, *(char **)b); }

static void list(int quiet)
{
    DIR *d = opendir(RCD);
    struct dirent *e;
    if (!d && quiet) return;              /* no services: nothing to start or stop */
    if (!d) { perror(RCD); exit(1); }
    while ((e = readdir(d)) && nnames < MAXSVC)
        if (e->d_name[0] != '.') names[nnames++] = strdup(e->d_name);
    closedir(d);
    qsort(names, nnames, sizeof names[0], cmp);
}

/* sh /etc/rc.d/NAME CMD; quiet sends its output to /dev/null */
static int run(char *name, char *cmd, int quiet)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s", RCD, name);
    if (access(path, R_OK) < 0) {
        fprintf(stderr, "service: %s does not exist in %s\n", name, RCD);
        return 1;
    }
    int pid = fork();
    if (pid < 0) { perror("service: fork"); return 1; }
    if (pid == 0) {
        if (quiet) {
            int fd = open("/dev/null", O_WRONLY);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        }
        execl("/bin/sh", "sh", path, cmd, (char *)0);
        perror("service: /bin/sh");
        _exit(127);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static int sysrc(char *name, char *value)
{
    char arg[256];
    snprintf(arg, sizeof arg, "%s_enable=%s", name, value);
    int pid = fork();
    if (pid < 0) { perror("service: fork"); return 1; }
    if (pid == 0) {
        execl("/bin/sysrc", "sysrc", arg, (char *)0);
        perror("service: /bin/sysrc");
        _exit(127);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static void usage(void)
{
    fprintf(stderr, "usage: service NAME start|stop|restart|status|onestart|enable|disable\n"
                    "       service -l | -e | -A start|stop\n");
    exit(2);
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "-l")) {
        list(0);
        for (int i = 0; i < nnames; i++) puts(names[i]);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "-e")) {
        list(0);
        for (int i = 0; i < nnames; i++)
            if (run(names[i], "enabled", 1) == 0) printf("%s/%s\n", RCD, names[i]);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "-A")) {
        int start = !strcmp(argv[2], "start");
        if (!start && strcmp(argv[2], "stop")) usage();
        list(1);
        /* First the log socket, then the clock (ntpdate: leases, logs and
         * certificates after it see the real time), then the rest by
         * name; stop in the reverse order. */
        static const char *early[] = { "syslogd", "ntpdate" };
        int ne = (int)(sizeof early / sizeof early[0]), have[2] = { 0, 0 };
        for (int k = 0; k < nnames; k++)
            for (int e = 0; e < ne; e++) if (!strcmp(names[k], early[e])) have[e] = 1;
        if (start)
            for (int e = 0; e < ne; e++) if (have[e]) run((char *)early[e], "start", 0);
        for (int k = 0; k < nnames; k++) {
            char *n = names[start ? k : nnames - 1 - k];
            int is_early = 0;
            for (int e = 0; e < ne; e++) if (!strcmp(n, early[e])) is_early = 1;
            if (!is_early) run(n, start ? "start" : "faststop", 0);
        }
        if (!start)
            for (int e = ne - 1; e >= 0; e--) if (have[e]) run((char *)early[e], "faststop", 0);
        return 0;
    }
    if (argc != 3 || argv[1][0] == '-') usage();
    if (!strcmp(argv[2], "enable")) return sysrc(argv[1], "YES");
    if (!strcmp(argv[2], "disable")) return sysrc(argv[1], "NO");
    return run(argv[1], argv[2], 0);
}
