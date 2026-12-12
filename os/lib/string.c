/* string.c - string and memory functions. */
#include <string.h>
#include <stdlib.h>

/* strlen, strcmp, memcpy, memset: os/lib/arch/trivm/string_s.tas on
 * trivm; memcpy and memset in os/lib/arch/x86_64/memops.tas on
 * x86-64 (REP MOVSB, REP STOSB); plain C otherwise */
#ifndef __trivm__
size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return p - s;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

#ifndef __x86_64__
void *memcpy(void *d, const void *s, size_t n)
{
    char *p = d;
    const char *q = s;
    while (n-- > 0) *p++ = *q++;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n-- > 0) *p++ = (char)c;
    return d;
}
#endif
#endif

/* collation in the C locale, the only one: byte (tryte) order */
int strcoll(const char *a, const char *b) { return strcmp(a, b); }

int strncmp(const char *a, const char *b, size_t n)
{
    while (n > 0 && *a && *a == *b) { a++; b++; n--; }
    return n ? *a - *b : 0;
}

char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }

char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n > 0 && *s) { *d++ = *s++; n--; }
    while (n-- > 0) *d++ = 0;
    return r;
}

char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }

char *strncat(char *d, const char *s, size_t n)
{
    char *e = d + strlen(d);
    while (n-- > 0 && *s) *e++ = *s++;
    *e = 0;
    return d;
}

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == c) return (char *)s;
        if (!*s) return 0;
    }
}

char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (;; s++) {
        if (*s == c) r = s;
        if (!*s) return (char *)r;
    }
}

char *strstr(const char *h, const char *n)
{
    size_t k = strlen(n);
    if (!k) return (char *)h;
    for (; *h; h++) if (*h == *n && !strncmp(h, n, k)) return (char *)h;
    return 0;
}

char *strdup(const char *s)
{
    char *p = malloc(strlen(s) + 1);
    if (p) strcpy(p, s);
    return p;
}

size_t strspn(const char *s, const char *accept)
{
    size_t n = 0;
    while (s[n] && strchr(accept, s[n])) n++;
    return n;
}

size_t strcspn(const char *s, const char *reject)
{
    size_t n = 0;
    while (s[n] && !strchr(reject, s[n])) n++;
    return n;
}

char *strtok(char *s, const char *delim)
{
    static char *save;
    if (s) save = s;
    if (!save) return 0;
    save += strspn(save, delim);
    if (!*save) { save = 0; return 0; }
    char *tok = save;
    save += strcspn(save, delim);
    if (*save) *save++ = 0; else save = 0;
    return tok;
}

/* word copies when both pointers are word aligned */
void *memmove(void *dst, const void *src, size_t n)
{
    char *d = dst;
    const char *s = src;
    if (d <= s || d >= s + n) return memcpy(dst, src, n);
    d += n;
    s += n;
    while (n-- > 0) *--d = *--s;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const char *x = a, *y = b;
    for (; n > 0; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const char *p = s;
    for (; n > 0; n--, p++) if (*p == c) return (void *)p;
    return 0;
}

void *memmem(const void *h, size_t hn, const void *n, size_t nn)
{
    const char *p = h;
    if (!nn) return (void *)h;
    if (nn > hn) return 0;
    for (size_t i = 0; i + nn <= hn; i++)
        if (!memcmp(p + i, n, nn)) return (void *)(p + i);
    return 0;
}
