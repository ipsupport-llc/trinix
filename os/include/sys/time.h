#ifndef _SYS_TIME_H
#define _SYS_TIME_H
#include <time.h>
#include <sys/select.h>
/* Set UTC as host root. tz must be null. */
int settimeofday(const struct timeval *tv, const void *tz);
int utimes(const char *path, const struct timeval *tv);
/* interval timers: ITIMER_REAL (SIGALRM) only, the same timer as
 * alarm(); ms resolution, fired at the kernel's 10 ms ticks.
 * ITIMER_VIRTUAL and ITIMER_PROF give EINVAL. */
#define ITIMER_REAL    0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF    2
struct itimerval { struct timeval it_interval, it_value; };
int setitimer(int which, struct itimerval *nv, struct itimerval *ov);
int getitimer(int which, struct itimerval *v);
#define timerisset(t) ((t)->tv_sec || (t)->tv_usec)
#define timerclear(t) ((t)->tv_sec = (t)->tv_usec = 0)
#define timercmp(a, b, CMP) ((a)->tv_sec == (b)->tv_sec ? (a)->tv_usec CMP (b)->tv_usec : (a)->tv_sec CMP (b)->tv_sec)
#define timeradd(a, b, r) do { (r)->tv_sec = (a)->tv_sec + (b)->tv_sec; (r)->tv_usec = (a)->tv_usec + (b)->tv_usec; \
    if ((r)->tv_usec >= 1000000) { (r)->tv_sec++; (r)->tv_usec -= 1000000; } } while (0)
#define timersub(a, b, r) do { (r)->tv_sec = (a)->tv_sec - (b)->tv_sec; (r)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
    if ((r)->tv_usec < 0) { (r)->tv_sec--; (r)->tv_usec += 1000000; } } while (0)
#endif
