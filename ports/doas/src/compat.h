#ifndef DOAS_COMPAT_H
#define DOAS_COMPAT_H

#include <stddef.h>

void err(int status, const char *format, ...);
void errx(int status, const char *format, ...);

void *reallocarray(void *ptr, size_t n, size_t size);
long long strtonum(const char *s, long long min, long long max,
    const char **error);
size_t strlcpy(char *dst, const char *src, size_t size);
size_t strlcat(char *dst, const char *src, size_t size);
void explicit_bzero(void *buf, size_t len);
int execvpe(const char *name, char **argv, char **envp);

#endif
