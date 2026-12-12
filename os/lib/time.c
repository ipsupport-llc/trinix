/* time.c - calendar time in UTC (civil-from-days, no time zones). */
#include <time.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/time.h>

long _getrealtime(struct timespec *ts);
long _setrealtime(const void *ts, long usec);

time_t time(time_t *t)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0) return -1;
    if (t) *t = ts.tv_sec;
    return ts.tv_sec;
}

clock_t clock(void) { return uptime(); }

int clock_gettime(clockid_t id, struct timespec *ts)
{
    if (id == CLOCK_REALTIME) return _getrealtime(ts);
    if (id != CLOCK_MONOTONIC && id != CLOCK_BOOTTIME) { errno = EINVAL; return -1; }
    if (!ts) { errno = EFAULT; return -1; }
    long ms = uptime();
    ts->tv_sec = ms / 1000;
    ts->tv_nsec = ms % 1000 * 1000000;
    return 0;
}

int clock_settime(clockid_t id, const struct timespec *ts)
{
    if (id != CLOCK_REALTIME) { errno = EINVAL; return -1; }
    return _setrealtime(ts, 0);
}

int gettimeofday(struct timeval *tv, void *tz)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0) return -1;
    if (tv) {
        tv->tv_sec = ts.tv_sec;
        tv->tv_usec = ts.tv_nsec / 1000;
    }
    return 0;
}

int settimeofday(const struct timeval *tv, const void *tz)
{
    if (tz) { errno = EINVAL; return -1; }
    return _setrealtime(tv, 1);
}

/* a caught signal ends the sleep early: -1, EINTR, and rem gets what
 * was left when it came (msleep's result, in ms) */
int nanosleep(struct timespec *req, struct timespec *rem)
{
    if (req->tv_nsec < 0 || req->tv_nsec >= 1000000000 || req->tv_sec < 0) { errno = EINVAL; return -1; }
    long left = msleep(req->tv_sec * 1000 + (req->tv_nsec + 999999) / 1000000);
    if (left < 0) return -1;
    if (rem) { rem->tv_sec = left / 1000; rem->tv_nsec = left % 1000 * 1000000; }
    if (left == 0) return 0;
    errno = EINTR;
    return -1;
}

static long days_from_civil(long y, long m, long d)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

struct tm *gmtime_r(time_t *t, struct tm *out)
{
    long s = *t, days = s / 86400, rem = s % 86400;
    if (rem < 0) { rem += 86400; days--; }
    out->tm_hour = (int)(rem / 3600);
    out->tm_min = (int)(rem / 60 % 60);
    out->tm_sec = (int)(rem % 60);
    out->tm_wday = (int)((days % 7 + 11) % 7);            /* 1970-01-01 was Thursday */
    long z = days + 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long y = yoe + era * 400;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    long d = doy - (153 * mp + 2) / 5 + 1;
    long m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    out->tm_year = (int)(y - 1900);
    out->tm_mon = (int)(m - 1);
    out->tm_mday = (int)d;
    out->tm_yday = (int)(days - days_from_civil(y, 1, 1));
    out->tm_isdst = 0;
    return out;
}

static struct tm tmbuf;
struct tm *gmtime(time_t *t) { return gmtime_r(t, &tmbuf); }
struct tm *localtime(time_t *t) { return gmtime_r(t, &tmbuf); }
struct tm *localtime_r(const time_t *t, struct tm *tm) { return gmtime_r((time_t *)t, tm); }   /* the time zone is UTC */

time_t timegm(struct tm *tm)
{
    long y = tm->tm_year + 1900 + tm->tm_mon / 12, m = tm->tm_mon % 12 + 1;
    if (m <= 0) { m += 12; y--; }
    return days_from_civil(y, m, tm->tm_mday) * 86400 + tm->tm_hour * 3600L +
           tm->tm_min * 60L + tm->tm_sec;
}

time_t mktime(struct tm *tm) { return timegm(tm); }
double difftime(time_t t1, time_t t0) { return (double)t1 - (double)t0; }

static char *wdays[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static char *months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug",
                          "Sep", "Oct", "Nov", "Dec" };

size_t strftime(char *s, size_t max, char *fmt, struct tm *tm)
{
    size_t n = 0;
    char tmp[64];
    for (; *fmt && n + 1 < max; fmt++) {
        if (*fmt != '%') { s[n++] = *fmt; continue; }
        fmt++;
        tmp[0] = 0;
        switch (*fmt) {
        case 'Y': snprintf(tmp, sizeof tmp, "%d", tm->tm_year + 1900); break;
        case 'y': snprintf(tmp, sizeof tmp, "%02d", tm->tm_year % 100); break;
        case 'm': snprintf(tmp, sizeof tmp, "%02d", tm->tm_mon + 1); break;
        case 'd': snprintf(tmp, sizeof tmp, "%02d", tm->tm_mday); break;
        case 'e': snprintf(tmp, sizeof tmp, "%2d", tm->tm_mday); break;
        case 'H': snprintf(tmp, sizeof tmp, "%02d", tm->tm_hour); break;
        case 'M': snprintf(tmp, sizeof tmp, "%02d", tm->tm_min); break;
        case 'S': snprintf(tmp, sizeof tmp, "%02d", tm->tm_sec); break;
        case 'j': snprintf(tmp, sizeof tmp, "%03d", tm->tm_yday + 1); break;
        case 'a': strcpy(tmp, wdays[tm->tm_wday % 7]); break;
        case 'b': case 'h': strcpy(tmp, months[tm->tm_mon % 12]); break;
        case 'Z': strcpy(tmp, "UTC"); break;
        case 'F': strftime(tmp, sizeof tmp, "%Y-%m-%d", tm); break;
        case 'T': strftime(tmp, sizeof tmp, "%H:%M:%S", tm); break;
        case 'R': strftime(tmp, sizeof tmp, "%H:%M", tm); break;
        case 'c': strftime(tmp, sizeof tmp, "%a %b %e %H:%M:%S %Y", tm); break;
        case 's': snprintf(tmp, sizeof tmp, "%ld", timegm(tm)); break;
        case '%': strcpy(tmp, "%"); break;
        default: tmp[0] = '%'; tmp[1] = *fmt; tmp[2] = 0; break;
        }
        for (char *p = tmp; *p && n + 1 < max; p++) s[n++] = *p;
        if (!*fmt) break;
    }
    s[n] = 0;
    return n;
}

static char ascbuf[32];

char *asctime(struct tm *tm)
{
    strftime(ascbuf, sizeof ascbuf, "%a %b %e %H:%M:%S %Y\n", tm);
    return ascbuf;
}

char *ctime(time_t *t) { return asctime(gmtime(t)); }

/* interval timers over the kernel's itimer (os/kernel/sigctl.c), in ms:
 * a nonzero time below 1 ms counts as 1 ms; the timer fires at the
 * kernel's ticks (10 ms) */
long _itimer(long which, long *nv, long *ov);

static long tv_ms(struct timeval *t) { return t->tv_sec * 1000 + (t->tv_usec + 999) / 1000; }

static void ms_tv(long ms, struct timeval *t)
{
    t->tv_sec = ms / 1000;
    t->tv_usec = ms % 1000 * 1000;
}

int setitimer(int which, struct itimerval *nv, struct itimerval *ov)
{
    long n[2], o[2];
    if (nv && (nv->it_value.tv_sec < 0 || nv->it_value.tv_usec < 0 || nv->it_value.tv_usec >= 1000000 ||
               nv->it_interval.tv_sec < 0 || nv->it_interval.tv_usec < 0 || nv->it_interval.tv_usec >= 1000000)) {
        errno = EINVAL;
        return -1;
    }
    if (nv) {
        n[0] = tv_ms(&nv->it_value);
        n[1] = tv_ms(&nv->it_interval);
    }
    if (_itimer(which, nv ? n : 0, o) < 0) return -1;
    if (ov) {
        ms_tv(o[0], &ov->it_value);
        ms_tv(o[1], &ov->it_interval);
    }
    return 0;
}

int getitimer(int which, struct itimerval *v) { return setitimer(which, 0, v); }
