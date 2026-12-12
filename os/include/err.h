#ifndef _ERR_H
#define _ERR_H
/* err(3) and warn(3), the BSDs' error messages with the program's
 * name. os/lib/bsd.c; __progname is argv[0], saved by crt0. */
#include <stdarg.h>
void err(int eval, const char *fmt, ...);
void errx(int eval, const char *fmt, ...);
void warn(const char *fmt, ...);
void warnx(const char *fmt, ...);
void errc(int eval, int code, const char *fmt, ...);
void warnc(int code, const char *fmt, ...);
void verr(int eval, const char *fmt, va_list ap);
void verrx(int eval, const char *fmt, va_list ap);
void vwarn(const char *fmt, va_list ap);
void vwarnx(const char *fmt, va_list ap);
void verrc(int eval, int code, const char *fmt, va_list ap);
void vwarnc(int code, const char *fmt, va_list ap);
#endif
