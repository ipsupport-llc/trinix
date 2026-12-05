/* compat.c - OpenBSD libc functions patch uses that trinix's libc lacks:
 * err(3), getopt_long(3), strlcpy, strlcat, reallocarray,
 * recallocarray, strtonum, fgetln (compat.h, err.h, getopt.h;
 * TRINIX.md).
 * trinix's own file. */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "compat.h"
#include "err.h"
#include "getopt.h"

#define PROGNAME "patch"

/* ---- err(3) ---- */

static void vwarnc(int code, const char *fmt, va_list ap)
{
	fprintf(stderr, "%s: ", PROGNAME);
	if (fmt) { vfprintf(stderr, (char *)fmt, ap); fprintf(stderr, ": "); }
	fprintf(stderr, "%s\n", strerror(code));
}

void vwarn(const char *fmt, va_list ap) { vwarnc(errno, fmt, ap); }

void vwarnx(const char *fmt, va_list ap)
{
	fprintf(stderr, "%s: ", PROGNAME);
	if (fmt) vfprintf(stderr, (char *)fmt, ap);
	fprintf(stderr, "\n");
}

void verr(int eval, const char *fmt, va_list ap) { vwarn(fmt, ap); exit(eval); }
void verrx(int eval, const char *fmt, va_list ap) { vwarnx(fmt, ap); exit(eval); }

void warn(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vwarn(fmt, ap);
	va_end(ap);
}

void warnc(int code, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vwarnc(code, fmt, ap);
	va_end(ap);
}

void warnx(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vwarnx(fmt, ap);
	va_end(ap);
}

void err(int eval, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vwarn(fmt, ap);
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

/* ---- getopt_long(3): short options as getopt(3), long ones as
 * --name, --name=value or --name value; no permutation (the first
 * operand ends the options, as POSIX says) ---- */

int optreset;
static int optpos;                      /* in a cluster of short options */

static int longopt(int argc, char *const *argv, const struct option *lo, int *idx)
{
	char *name = argv[optind] + 2, *eq = strchr(name, '=');
	size_t n = eq ? (size_t)(eq - name) : strlen(name);
	int i, hit = -1;

	optind++;
	for (i = 0; lo[i].name; i++) {
		if (strncmp(lo[i].name, name, n))
			continue;
		if (strlen(lo[i].name) == n) { hit = i; break; }   /* exact */
		if (hit >= 0) {                                    /* two prefixes */
			if (opterr) fprintf(stderr, "%s: option --%.*s is ambiguous\n", PROGNAME, (int)n, name);
			return '?';
		}
		hit = i;
	}
	if (hit < 0) {
		if (opterr) fprintf(stderr, "%s: unknown option --%.*s\n", PROGNAME, (int)n, name);
		return '?';
	}
	optarg = 0;
	if (eq) {
		if (lo[hit].has_arg == no_argument) {
			if (opterr) fprintf(stderr, "%s: option --%s takes no argument\n", PROGNAME, lo[hit].name);
			return '?';
		}
		optarg = eq + 1;
	} else if (lo[hit].has_arg == required_argument) {
		if (optind >= argc) {
			if (opterr) fprintf(stderr, "%s: option --%s needs an argument\n", PROGNAME, lo[hit].name);
			return '?';
		}
		optarg = argv[optind++];
	}
	if (idx) *idx = hit;
	if (lo[hit].flag) { *lo[hit].flag = lo[hit].val; return 0; }
	return lo[hit].val;
}

int getopt_long(int argc, char *const *argv, const char *opts,
                const struct option *lo, int *idx)
{
	char *a, *p;
	int c;

	if (optreset || optind == 0) {
		optreset = 0;
		optpos = 0;
		if (optind == 0) optind = 1;
	}
	if (opts[0] == '+' || opts[0] == '-') opts++;
	if (optpos == 0) {
		if (optind >= argc || !argv[optind] || argv[optind][0] != '-' || !argv[optind][1])
			return -1;
		if (!strcmp(argv[optind], "--")) { optind++; return -1; }
		if (argv[optind][1] == '-') return longopt(argc, argv, lo, idx);
		optpos = 1;
	}
	a = argv[optind];
	c = a[optpos++];
	p = c == ':' ? 0 : strchr(opts, c);
	if (!p) {
		optopt = c;
		if (!a[optpos]) { optind++; optpos = 0; }
		if (opterr && opts[0] != ':') fprintf(stderr, "%s: unknown option -%c\n", PROGNAME, c);
		return '?';
	}
	if (p[1] != ':') {                     /* no argument */
		if (!a[optpos]) { optind++; optpos = 0; }
		return c;
	}
	optarg = 0;
	if (a[optpos]) optarg = a + optpos;    /* -xVALUE */
	else if (p[2] != ':') {                /* -x VALUE */
		if (optind + 1 >= argc) {
			optopt = c;
			optind++;
			optpos = 0;
			if (opts[0] == ':') return ':';
			if (opterr) fprintf(stderr, "%s: option -%c needs an argument\n", PROGNAME, c);
			return '?';
		}
		optarg = argv[++optind];
	}
	optind++;
	optpos = 0;
	return c;
}

/* ---- strings, arrays, numbers ---- */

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

void *reallocarray(void *p, size_t n, size_t size)
{
	if (size && n > SIZE_MAX / size) { errno = ENOMEM; return 0; }
	return realloc(p, n * size);
}

/* recallocarray: as reallocarray, the new part zeroed (and the old
 * part's tail too when it shrinks, as OpenBSD's clears what it frees) */
void *recallocarray(void *p, size_t oldn, size_t n, size_t size)
{
	size_t olds, news;
	char *q;

	if (size && (n > SIZE_MAX / size || oldn > SIZE_MAX / size)) { errno = ENOMEM; return 0; }
	olds = oldn * size;
	news = n * size;
	if (!(q = malloc(news ? news : 1))) return 0;
	if (p) {
		memcpy(q, p, olds < news ? olds : news);
		memset(p, 0, olds);
		free(p);
	}
	if (news > olds) memset(q + olds, 0, news - olds);
	return q;
}

long long strtonum(const char *s, long long min, long long max, const char **errstr)
{
	char *end;
	long long v;

	*errstr = 0;
	if (min > max) { *errstr = "invalid"; errno = EINVAL; return 0; }
	errno = 0;
	v = strtoll(s, &end, 10);	/* ERANGE and LLONG_MIN or LLONG_MAX out of range */
	if (end == s || *end) { *errstr = "invalid"; errno = EINVAL; return 0; }
	if ((errno == ERANGE && v < 0) || v < min) { *errstr = "too small"; errno = ERANGE; return 0; }
	if (errno == ERANGE || v > max) { *errstr = "too large"; errno = ERANGE; return 0; }
	return v;
}

/* fgetln: the next line with its newline, not terminated, valid until
 * the next call */
char *fgetln(FILE *f, size_t *len)
{
	static char *buf;
	static size_t cap;
	ssize_t n = getline(&buf, &cap, f);

	if (n <= 0) return 0;
	*len = n;
	return buf;
}
