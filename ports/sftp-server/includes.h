#ifndef SFTP_INCLUDES_H
#define SFTP_INCLUDES_H

#include <sys/types.h>
#include <stdint.h>
#include <stdarg.h>
#include <strings.h>
#include <paths.h>
#include "openbsd-compat/vis.h"

#define HAVE_FCHMOD 1
#define HAVE_FCHOWN 1  /* libc reports ENOSYS for descriptor ownership changes */
#define HAVE_GETRLIMIT 1
#define HAVE_STRUCT_PASSWD_PW_GECOS 1
#define O_ACCMODE (O_RDONLY | O_WRONLY | O_RDWR)
#define VA_COPY(dst, src) va_copy(dst, src)
#define FSID_TO_ULONG(id) (id)
#define MINIMUM(a, b) ((a) < (b) ? (a) : (b))
#define MAXIMUM(a, b) ((a) > (b) ? (a) : (b))
#define FMT_SCALED_STRSIZE 7
#define __predict_false(x) (x)
#define DEF_WEAK(symbol)
#define ROUNDUP(x, y) ((((x) + (y) - 1) / (y)) * (y))
#define getpagesize() sysconf(_SC_PAGESIZE)

extern char *__progname;
void *reallocarray(void *, size_t, size_t);
void *recallocarray(void *, size_t, size_t, size_t);
void explicit_bzero(void *, size_t);
void freezero(void *, size_t);
char *strsep(char **, const char *);
size_t strlcpy(char *, const char *, size_t);
size_t strlcat(char *, const char *, size_t);
void strmode(int, char *);
int fmt_scaled(long long, char *);
char *user_from_uid(uid_t, int);
char *group_from_gid(gid_t, int);

#endif
