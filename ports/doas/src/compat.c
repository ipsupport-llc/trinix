#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"

static void report(int status, int error, const char *format, va_list ap)
{
	fprintf(stderr, "doas: ");
	if (format)
		vfprintf(stderr, (char *)format, ap);
	if (error)
		fprintf(stderr, "%s%s", format ? ": " : "", strerror(error));
	fprintf(stderr, "\n");
	exit(status);
}

void err(int status, const char *format, ...)
{
	int error = errno;
	va_list ap;

	va_start(ap, format);
	report(status, error, format, ap);
	va_end(ap);
}

void errx(int status, const char *format, ...)
{
	va_list ap;

	va_start(ap, format);
	report(status, 0, format, ap);
	va_end(ap);
}
