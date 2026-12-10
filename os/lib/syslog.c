/* Send one log record over AF_UNIX to syslogd. When nothing listens at
 * /var/run/log (syslogd is not enabled, or not up yet) a record from root
 * (login, su) goes into the kernel log instead, so dmesg still shows
 * it; other users' records are not let into the kernel ring, where
 * they could push out the kernel's own messages. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/klog.h>
#include <syslog.h>
#include <unistd.h>

static char ident[64] = "syslog";
static int log_opt, log_fac = LOG_USER, log_mask = 255;

void openlog(char *name, int opt, int facility)
{
    if (name) snprintf(ident, sizeof ident, "%s", name);
    log_opt = opt;
    log_fac = facility & LOG_FACMASK;
    if (!log_fac || log_fac > LOG_LOCAL7) log_fac = LOG_USER;
}

void closelog(void)
{
    openlog("syslog", 0, LOG_USER);
}

int setlogmask(int mask)
{
    int prev = log_mask;
    if (mask) log_mask = mask & 255;
    return prev;
}

static int deliver(char *line, int n)
{
    struct sockaddr_un sa;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (fd < 0) return 0;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strcpy(sa.sun_path, _PATH_LOG);
    /* a full queue (syslogd busy) gets a few tries over 50 ms; no
     * listener at all is not waited for */
    int ok = 0;
    for (int i = 0; i < 6; i++) {
        if (sendto(fd, line, n, 0, (struct sockaddr *)&sa, SUN_LEN(&sa)) == n) { ok = 1; break; }
        if (errno != ENOBUFS && errno != EAGAIN && errno != EINTR) break;
        msleep(10);
    }
    close(fd);
    return ok;
}

void vsyslog(int prio, char *fmt, va_list ap)
{
    if (!(log_mask & LOG_MASK(prio & LOG_PRIMASK))) return;
    int saved = errno;
    int facility = prio & LOG_FACMASK;
    if (!facility || facility > LOG_LOCAL7) facility = log_fac;

    char msg[512], line[600];
    vsnprintf(msg, sizeof msg, fmt, ap);
    int len = strlen(msg);
    while (len && (msg[len - 1] == '\n' || msg[len - 1] == '\r')) msg[--len] = 0;
    int prefix = snprintf(line, sizeof line, "<%d>", LOG_MAKEPRI(facility, prio & LOG_PRIMASK));
    char *body = line + prefix;
    if (log_opt & LOG_PID)
        snprintf(body, sizeof line - prefix, "%s[%d]: %s", ident, (int)getpid(), msg);
    else snprintf(body, sizeof line - prefix, "%s: %s", ident, msg);
    len = strlen(body);
    int ok = deliver(line, prefix + len);
    /* Add the final newline for stream destinations. */
    body[len++] = '\n';
    if (log_opt & LOG_PERROR) write(2, body, len);
    if (!ok && geteuid() == 0) klogctl(KLOG_APPEND, body, len);
    if (!ok && (log_opt & LOG_CONS)) {
        int fd = open("/dev/console", O_WRONLY | O_NONBLOCK);
        if (fd >= 0) { write(fd, body, len); close(fd); }
    }
    errno = saved;
}

void syslog(int prio, char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsyslog(prio, fmt, ap);
    va_end(ap);
}
