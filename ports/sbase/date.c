/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "util.h"

static void
usage(void)
{
#ifdef __trinix__
	eprintf("usage: %s [-u] [-d time] [+format | mmddHHMM[[CC]yy]]\n"
	        "       %s -s 'YYYY-MM-DD HH:MM:SS'\n", argv0, argv0);
#else
	eprintf("usage: %s [-u] [-d time] [+format | mmddHHMM[[CC]yy]]\n", argv0);
#endif
}

static int
datefield(const char *s, size_t i)
{
	if (!isdigit(s[i]) || !isdigit(s[i+1]))
		eprintf("invalid date format: %s\n", s);

	return (s[i] - '0') * 10 + (s[i+1] - '0');
}

static void
applydate(struct tm *date, const char *s)
{
	struct timespec ts;

#ifdef __trinix__
	if (date->tm_mon < 0 || date->tm_mon > 11 || date->tm_mday < 1 ||
	    date->tm_mday > 31 || date->tm_hour > 23 || date->tm_min > 59 ||
	    date->tm_sec > 59)
		eprintf("invalid date: %s\n", s);
#endif
	ts.tv_sec = mktime(date);
#ifdef __trinix__
	struct tm check;
	gmtime_r(&ts.tv_sec, &check);
	if (check.tm_year != date->tm_year || check.tm_mon != date->tm_mon ||
	    check.tm_mday != date->tm_mday)
		eprintf("invalid date: %s\n", s);
#else
	if (ts.tv_sec == -1)
		eprintf("mktime:");
#endif
	ts.tv_nsec = 0;

	if (clock_settime(CLOCK_REALTIME, &ts) == -1)
		eprintf("clock_settime:");
}

static void
setdate(const char *s, struct tm *now)
{
	struct tm date;

	switch (strlen(s)) {
	case 8:
		date.tm_year = now->tm_year;
		break;
	case 10:
		date.tm_year = datefield(s, 8);
		if (date.tm_year < 69)
			date.tm_year += 100;
		break;
	case 12:
		date.tm_year = ((datefield(s, 8) - 19) * 100) + datefield(s, 10);
		break;
	default:
		eprintf("invalid date format: %s\n", s);
		break;
	}

	date.tm_mon = datefield(s, 0) - 1;
	date.tm_mday = datefield(s, 2);
	date.tm_hour = datefield(s, 4);
	date.tm_min = datefield(s, 6);
	date.tm_sec = 0;
	date.tm_isdst = -1;
	applydate(&date, s);
}

#ifdef __trinix__
static void
setiso(const char *s)
{
	struct tm date;
	if (strlen(s) != 19 || s[4] != '-' || s[7] != '-' ||
	    (s[10] != ' ' && s[10] != 'T') || s[13] != ':' || s[16] != ':')
		eprintf("invalid date format: %s\n", s);
	date.tm_year = datefield(s, 0) * 100 + datefield(s, 2) - 1900;
	date.tm_mon = datefield(s, 5) - 1;
	date.tm_mday = datefield(s, 8);
	date.tm_hour = datefield(s, 11);
	date.tm_min = datefield(s, 14);
	date.tm_sec = datefield(s, 17);
	date.tm_isdst = -1;
	applydate(&date, s);
}
#endif

int
main(int argc, char *argv[])
{
	struct tm *now;
	time_t t;
	char buf[BUFSIZ], *fmt = "%a %b %e %H:%M:%S %Z %Y";

#ifdef __trinix__
	const char *setting = NULL;
	int display_time = 0;
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) < 0)
		eprintf("clock_gettime:");
	t = ts.tv_sec;
#else
	t = time(NULL);
	if (t == -1)
		eprintf("time:");
#endif

	ARGBEGIN {
#ifdef __trinix__
	case 's':
		if (setting)
			usage();
		setting = EARGF(usage());
		break;
#endif
	case 'd':
#ifdef __trinix__
		display_time = 1;
#endif
		t = estrtonum(EARGF(usage()), 0, LLONG_MAX);
		break;
	case 'u':
		if (setenv("TZ", "UTC0", 1) < 0)
			eprintf("setenv:");
		break;
	default:
		usage();
	} ARGEND

#ifdef __trinix__
	if (setting) {
		if (argc || display_time)
			usage();
		setiso(setting);
		return 0;
	}
#endif
	if (!(now = localtime(&t)))
		eprintf("localtime:");
	if (argc) {
		if (argc != 1)
			usage();
		if (argv[0][0] != '+') {
			setdate(argv[0], now);
			return 0;
		}
		fmt = &argv[0][1];
	}

	strftime(buf, sizeof(buf), fmt, now);
	puts(buf);

	return fshut(stdout, "<stdout>");
}
