/* strings.c - the old BSD names in <strings.h>: index, rindex, bcmp. In
 * their own object, so a program with its own index (a common name)
 * still links with the rest of libc. */
#include <string.h>
#include <strings.h>

char *index(const char *s, int c) { return strchr((char *)s, c); }
char *rindex(const char *s, int c) { return strrchr((char *)s, c); }
int bcmp(const void *a, const void *b, size_t n) { return memcmp((void *)a, (void *)b, n) != 0; }

int ffs(int x)
{
    int n = 1;
    if (!x) return 0;
    while (!(x & 1)) { x >>= 1; n++; }
    return n;
}
