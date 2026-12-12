#ifndef _STRINGS_H
#define _STRINGS_H
#include <stddef.h>
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, size_t n);
char *index(const char *s, int c);          /* strchr, strrchr, memcmp */
char *rindex(const char *s, int c);
int bcmp(const void *a, const void *b, size_t n);
#define bzero(p, n) memset((p), 0, (n))
#define bcopy(s, d, n) memmove((d), (s), (n))
int ffs(int x);
#endif
