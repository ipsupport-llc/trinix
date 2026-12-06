/* compat.h - what OpenBSD's patch takes from OpenBSD's libc and
 * trinix's libc does not have (TRINIX.md). common.h includes it under
 * __trinix__; compat.c has the code, under names of its own
 * (compat_*) so that a libc that gains one of them later does not
 * clash with it. trinix's own file. */
#ifndef PATCH_COMPAT_H
#define PATCH_COMPAT_H
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>
#include "err.h"

#define __dead
/* OpenBSD's sandboxing: nothing to restrict on trinix */
#define pledge(promises, execpromises) 0
#define unveil(path, perms) 0

#define sig_t compat_sig_t
typedef void (*sig_t)(int);
#define strlcpy compat_strlcpy
#define strlcat compat_strlcat
#define reallocarray compat_reallocarray
#define strtonum compat_strtonum
#define recallocarray compat_recallocarray
#define fgetln compat_fgetln
size_t strlcpy(char *dst, const char *src, size_t n);
size_t strlcat(char *dst, const char *src, size_t n);
void *reallocarray(void *p, size_t n, size_t size);
long long strtonum(const char *s, long long min, long long max, const char **errstr);
void *recallocarray(void *p, size_t oldn, size_t n, size_t size);
char *fgetln(FILE *f, size_t *len);
#endif
