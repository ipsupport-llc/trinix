/* bsd.c - small BSD library functions ports use: err(3) and warn(3),
 * strlcpy/strlcat, strsep, reallocarray and strtonum. */
#include <errno.h>
#include <err.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern char *__progname;            /* argv[0], in crt0 */

static const char *progname(void)
{
    const char *p;
    if (!__progname || !*__progname) return "prog";
    p = strrchr(__progname, '/');
    return p && p[1] ? p + 1 : __progname;
}

static void vwarncode(int code, const char *fmt, va_list ap)
{
    fprintf(stderr, "%s: ", progname());
    if (fmt) {
        vfprintf(stderr, (char *)fmt, ap);
        fprintf(stderr, ": ");
    }
    fprintf(stderr, "%s\n", strerror(code));
}

void vwarn(const char *fmt, va_list ap)
{
    int e = errno;
    vwarncode(e, fmt, ap);
}

void vwarnx(const char *fmt, va_list ap)
{
    fprintf(stderr, "%s: ", progname());
    if (fmt) vfprintf(stderr, (char *)fmt, ap);
    fprintf(stderr, "\n");
}

void warn(const char *fmt, ...)
{
    int e = errno;
    va_list ap;
    va_start(ap, fmt);
    vwarncode(e, fmt, ap);
    va_end(ap);
}

void warnx(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vwarnx(fmt, ap);
    va_end(ap);
}

void vwarnc(int code, const char *fmt, va_list ap)
{
    vwarncode(code, fmt, ap);
}

void warnc(int code, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vwarncode(code, fmt, ap);
    va_end(ap);
}

void verr(int eval, const char *fmt, va_list ap)
{
    vwarn(fmt, ap);
    exit(eval);
}

void verrx(int eval, const char *fmt, va_list ap)
{
    vwarnx(fmt, ap);
    exit(eval);
}

void err(int eval, const char *fmt, ...)
{
    int e = errno;
    va_list ap;
    va_start(ap, fmt);
    vwarncode(e, fmt, ap);
    va_end(ap);
    exit(eval);
}

void errx(int eval, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vwarnx(fmt, ap);
    va_end(ap);
    exit(eval);
}

void verrc(int eval, int code, const char *fmt, va_list ap)
{
    vwarncode(code, fmt, ap);
    exit(eval);
}

void errc(int eval, int code, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vwarncode(code, fmt, ap);
    va_end(ap);
    exit(eval);
}

size_t strlcpy(char *dst, const char *src, size_t n)
{
    size_t len = strlen(src);
    if (n) {
        size_t k = len < n - 1 ? len : n - 1;
        memcpy(dst, src, k);
        dst[k] = 0;
    }
    return len;
}

size_t strlcat(char *dst, const char *src, size_t n)
{
    size_t d = strnlen(dst, n);
    if (d == n) return n + strlen(src);
    return d + strlcpy(dst + d, src, n - d);
}

char *strsep(char **sp, const char *delim)
{
    char *s = *sp, *p;
    if (!s) return 0;
    p = strpbrk(s, delim);
    if (!p) {
        *sp = 0;
        return s;
    }
    *p = 0;
    *sp = p + 1;
    return s;
}

void *reallocarray(void *p, size_t n, size_t size)
{
    if (size && n > SIZE_MAX / size) {
        errno = ENOMEM;
        return 0;
    }
    return realloc(p, n * size);
}

long long strtonum(const char *s, long long min, long long max, const char **errstr)
{
    char *end;
    long long v;

    if (errstr) *errstr = 0;
    if (min > max) {
        if (errstr) *errstr = "invalid";
        errno = EINVAL;
        return 0;
    }
    errno = 0;
    v = strtoll((char *)s, &end, 10);
    if (end == (char *)s || *end) {
        if (errstr) *errstr = "invalid";
        errno = EINVAL;
        return 0;
    }
    if ((errno == ERANGE && v < 0) || v < min) {
        if (errstr) *errstr = "too small";
        errno = ERANGE;
        return 0;
    }
    if (errno == ERANGE || v > max) {
        if (errstr) *errstr = "too large";
        errno = ERANGE;
        return 0;
    }
    return v;
}
