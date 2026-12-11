#ifndef _SYSLOG_H
#define _SYSLOG_H
#include <stdarg.h>
#define _PATH_LOG "/var/run/log"     /* syslogd's socket; /dev/log is a link to it (devfs(4)) */
#define LOG_EMERG 0
#define LOG_ALERT 1
#define LOG_CRIT 2
#define LOG_ERR 3
#define LOG_WARNING 4
#define LOG_NOTICE 5
#define LOG_INFO 6
#define LOG_DEBUG 7
#define LOG_KERN 0
#define LOG_USER 8
#define LOG_DAEMON 24
#define LOG_AUTH 32
#define LOG_LOCAL0 128
#define LOG_LOCAL1 136
#define LOG_LOCAL2 144
#define LOG_LOCAL3 152
#define LOG_LOCAL4 160
#define LOG_LOCAL5 168
#define LOG_LOCAL6 176
#define LOG_LOCAL7 184
#define LOG_MAIL 16
#define LOG_LPR 48
#define LOG_NEWS 56
#define LOG_UUCP 64
#define LOG_CRON 72
#define LOG_AUTHPRIV 80
#define LOG_FTP 88
#define LOG_SYSLOG 40
#define LOG_PRIMASK 7
#define LOG_FACMASK 1016
#define LOG_MAKEPRI(f, p) ((f) | (p))
#define INTERNAL_NOPRI 16
#define LOG_NOWAIT 16
#define LOG_ODELAY 4
typedef struct _code { char *c_name; int c_val; } CODE;
#ifdef SYSLOG_NAMES
static CODE prioritynames[] = {
    { "alert", 1 }, { "crit", 2 }, { "debug", 7 }, { "emerg", 0 }, { "err", 3 },
    { "error", 3 }, { "info", 6 }, { "none", 16 }, { "notice", 5 }, { "panic", 0 },
    { "warn", 4 }, { "warning", 4 }, { 0, -1 }
};
static CODE facilitynames[] = {
    { "auth", 32 }, { "authpriv", 80 }, { "cron", 72 }, { "daemon", 24 }, { "ftp", 88 },
    { "kern", 0 }, { "lpr", 48 }, { "mail", 16 }, { "news", 56 }, { "security", 32 },
    { "syslog", 40 }, { "user", 8 }, { "uucp", 64 }, { "local0", 128 }, { "local1", 136 },
    { "local2", 144 }, { "local3", 152 }, { "local4", 160 }, { "local5", 168 },
    { "local6", 176 }, { "local7", 184 }, { 0, -1 }
};
#endif
#define LOG_PID 1
#define LOG_CONS 2
#define LOG_NDELAY 8
#define LOG_PERROR 32
#define LOG_MASK(p) (1 << (p))
#define LOG_UPTO(p) ((1 << ((p) + 1)) - 1)
void openlog(char *ident, int opt, int facility);
void syslog(int prio, char *fmt, ...);
void vsyslog(int prio, char *fmt, va_list ap);
void closelog(void);
int setlogmask(int mask);
#endif
