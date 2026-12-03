/* err.h - err(3) and warn(3), which trinix's libc does not have; the
 * code is in compat.c, under names of its own (TRINIX.md). trinix's
 * own file. */
#ifndef _ERR_H
#define _ERR_H
#include <stdarg.h>
#define err compat_err
#define errx compat_errx
#define warn compat_warn
#define warnx compat_warnx
#define warnc compat_warnc
#define verr compat_verr
#define verrx compat_verrx
#define vwarn compat_vwarn
#define vwarnx compat_vwarnx
void err(int eval, const char *fmt, ...);
void errx(int eval, const char *fmt, ...);
void warn(const char *fmt, ...);
void warnx(const char *fmt, ...);
void warnc(int code, const char *fmt, ...);
void verr(int eval, const char *fmt, va_list ap);
void verrx(int eval, const char *fmt, va_list ap);
void vwarn(const char *fmt, va_list ap);
void vwarnx(const char *fmt, va_list ap);
#endif
