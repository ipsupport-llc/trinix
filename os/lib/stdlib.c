/* stdlib.c - memory allocator, number parsing, exit, qsort, rand. */
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <signal.h>
#include <math.h>
#include <limits.h>
#include "fpconv.h"

/* ---- threads: the calling thread's block, errno, lock words ---- */
int __threaded;
static struct __pthread main_thread;

struct __pthread *__self(void)
{
    long here;
    long sp = (long)&here;
    if (sp >= __MAIN_LO) return &main_thread;
    return (struct __pthread *)(sp - sp % __TSTACK + __TSTACK - sizeof(struct __pthread));
}

int *__errno(void) { return &__self()->err; }

/* a system call's error (sys.tas's sysret): errno, except that
 * ECANCELED from a cancellation point ends a cancelled thread */
void __sysfail(long e)
{
    if (e == ECANCELED) __pthread_cancelled();
    __self()->err = (int)e;
}

/* a lock word, as in Drepper's "Futexes are tricky": 0 free, 1 taken,
 * 2 taken and someone may sleep on it. Every access is a CAS (a plain
 * word store is three tryte stores to the other harts). */
static long xchg(int *l, long v)
{
    for (;;) {
        long o = __casi(l, 0, 0);       /* a read: 0 stays 0 */
        if (__casi(l, o, v) == o) return o;
    }
}

void __lockw(int *l)
{
    long c = __casi(l, 0, 1);
    if (!c) return;
    for (int i = 0; i < 64 && c; i++) {        /* a short spin: the holder may be on another hart */
        if (*l == 0) c = __casi(l, 0, 1);
    }
    if (!c) return;
    if (c != 2) c = xchg(l, 2);
    while (c) {
        _futex(l, FUTEX_WAIT, 2, 0);
        c = xchg(l, 2);
    }
}

void __unlockw(int *l)
{
    if (__casi(l, 1, 0) == 1) return;
    __casi(l, 2, 0);
    _futex(l, FUTEX_WAKE, 1, 0);
}

/* fork: in a threaded process pthread.c's hooks take malloc and stdio
 * around the call (only that thread goes on in the child) */
void (*__fork_hooks[3])(void);
int _fork(void);

int fork(void)
{
    if (!__fork_hooks[0]) return _fork();
    __fork_hooks[0]();
    int r = _fork();
    __fork_hooks[r == 0 ? 2 : 1]();
    return r;
}

/* the harts: "processor" lines of /proc/cpuinfo (sysconf) */
long __nharts(void)
{
    char buf[2048];
    long n = 0, k, c = 0;
    int fd = open("/proc/cpuinfo", O_RDONLY);
    if (fd < 0) return 1;
    while ((k = read(fd, buf + n, sizeof buf - 1 - n)) > 0) n += k;
    close(fd);
    buf[n] = 0;
    for (char *p = buf; (p = strstr(p, "processor")) != 0; p++) c++;
    return c ? c : 1;
}

static int mlock;
void __malloc_lock(void) { if (__threaded) __lockw(&mlock); }
void __malloc_unlock(void) { if (__threaded) __unlockw(&mlock); }


/* first-fit allocator over sbrk. Header: size of the block in words
 * (including the header) and the next free block.
 *
 * With MALLOC_CHECK set in the environment the allocator checks itself:
 * every block gets a canary word after its end (an allocated block
 * keeps its requested size in the unused `next` field), free() verifies
 * the canary and the pointer, and both walk the free list. Freed blocks
 * are not reused but filled with a poison value, and the last QN of
 * them are checked on every call, which catches writes after free. A
 * violation prints a message and abort()s, which leaves a core for tdb. */
struct hdr { long size; struct hdr *next; };
static struct hdr *freelist;

/* Small blocks are recycled through one list per exact size, so the
 * common malloc/free of a few words does not walk the free list. */
#define NSMALL 48
static struct hdr *small[NSMALL];

#define HW 2                       /* header words */
#define WORD sizeof(long)          /* malloc counts in words */
#define CANARY 1594323L            /* 3^13 */

static int mcheck = -1;
static void free_block(struct hdr *b);

static void mfail(char *what, void *p)
{
    char buf[120];
    snprintf(buf, sizeof buf, "malloc check: %s (block %ld)\n", what, (long)p);
    write(2, buf, strlen(buf));
    abort();
}

#define POISON (-1162261467L)        /* -3^19 */
#define QN 256
static long *quar[QN];
static int qpos;

static void check_quarantine(void)
{
    for (int i = 0; i < QN; i++) {
        long *u = quar[i];
        if (!u) continue;
        long w = (((struct hdr *)(u - HW))->size) - HW;
        for (long k = 0; k < w; k++)
            if (u[k] != POISON) mfail("write after free", u);
    }
}

static void walk(void)
{
    check_quarantine();
    struct hdr *p, *prev = 0;
    for (p = freelist; p; prev = p, p = p->next) {
        if ((long)p % WORD || (long)p <= 0 || p <= prev) mfail("free list corrupted", p);
        if (p->size < HW + 1) mfail("free block with a bad size", p);
    }
}

static void *malloc_(size_t n)
{
    if (mcheck < 0) mcheck = getenv("MALLOC_CHECK") != 0;
    long words = (n + (WORD - 1)) / WORD + HW + (mcheck ? 1 : 0);
    struct hdr *p, **pp;
    if (n <= 0) words = HW + 1 + (mcheck ? 1 : 0);
    if (mcheck) walk();
    if (words < NSMALL && (p = small[words]) != 0) {
        small[words] = p->next;
        goto got;
    }
    for (pp = &freelist; (p = *pp) != 0; pp = &p->next) {
        if (p->size >= words) {
            if (p->size > words + HW + 4) {
                struct hdr *rest = (struct hdr *)((long *)p + words);
                rest->size = p->size - words;
                rest->next = p->next;
                *pp = rest;
                p->size = words;
            } else *pp = p->next;
            goto got;
        }
    }
    long grow = words < 2187 ? 2187 : words;
    p = sbrk(grow * WORD);
    if ((long)p == -1) { errno = ENOMEM; return 0; }
    p->size = grow;
    if (grow > words + HW + 4) {
        struct hdr *rest = (struct hdr *)((long *)p + words);
        rest->size = grow - words;
        rest->next = 0;
        free_block(rest);
        p->size = words;
    }
got:
    if (mcheck) {
        /* fresh blocks hold garbage, as reused ones would */
        for (long k = 0; k < (n + (WORD - 1)) / WORD; k++) ((long *)p)[HW + k] = 1162261467L - k;
        p->next = (struct hdr *)(long)n;
        ((long *)p)[HW + (n + (WORD - 1)) / WORD] = CANARY;
    }
    return (long *)p + HW;
}

/* put a block back on the free list, sorted by address, merged */
static void free_block(struct hdr *b)
{
    struct hdr *p, **pp;
    for (pp = &freelist; (p = *pp) != 0 && p < b; pp = &p->next) ;
    b->next = p;
    *pp = b;
    if (p && (long *)b + b->size == (long *)p) { b->size += p->size; b->next = p->next; }
    if (pp != &freelist) {
        struct hdr *prev = (struct hdr *)((char *)pp - WORD);    /* pp is &prev->next */
        if ((long *)prev + prev->size == (long *)b) { prev->size += b->size; prev->next = b->next; }
    }
}

static void free_(void *ptr)
{
    if (!ptr) return;
    struct hdr *b = (struct hdr *)((long *)ptr - HW);
    if (mcheck > 0) {
        if ((long)ptr % WORD) mfail("free of a misaligned pointer", ptr);
        long n = (long)b->next;
        if (n < 0 || n > b->size * WORD) mfail("free of a pointer malloc did not return (or a double free)", ptr);
        if (((long *)b)[HW + (n + (WORD - 1)) / WORD] != CANARY) mfail("write past the end of the block", ptr);
        walk();
        b->next = (struct hdr *)-1L;             /* marks it freed (double free) */
        for (long k = 0; k < b->size - HW; k++) ((long *)ptr)[k] = POISON;
        quar[qpos] = (long *)ptr;
        qpos = (qpos + 1) % QN;
        return;                                   /* never reused */
    }
    if (b->size < NSMALL) {
        b->next = small[b->size];
        small[b->size] = b;
        return;
    }
    free_block(b);
}

void *malloc(size_t n)
{
    if (!__threaded) return malloc_(n);
    __lockw(&mlock);
    void *p = malloc_(n);
    __unlockw(&mlock);
    return p;
}

void free(void *ptr)
{
    if (!__threaded) { free_(ptr); return; }
    __lockw(&mlock);
    free_(ptr);
    __unlockw(&mlock);
}

/* with the lock held: a region of trytes from sbrk becomes free memory */
void __malloc_give(void *p, long trytes)
{
    long w = trytes / WORD;
    if (w < HW + 4 || (long)p % WORD) return;
    struct hdr *b = p;
    b->size = w;
    free_block(b);
}

/* for the bit-operator helpers (rt.c), which also link without libc */
void *__rt_alloc(long n) { return malloc(n); }

void *calloc(size_t n, size_t size)
{
    void *p = malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}

void *realloc(void *ptr, size_t n)
{
    if (!ptr) return malloc(n);
    struct hdr *b = (struct hdr *)((long *)ptr - HW);
    long have = (b->size - HW) * WORD;
    if (mcheck > 0) have = (long)b->next;        /* the requested size */
    else if (have >= n) return ptr;
    if (have > n) have = n;
    void *q = malloc(n);
    if (!q) return 0;
    memcpy(q, ptr, have);
    free(ptr);
    return q;
}

/* ---- strtol and its kin ---- */

static int digit(long c)               /* its value in bases up to 36, else 99 */
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A' + 10);
    return 99;
}

/* past the blanks, the sign and the base's prefix ("0x" only when a
 * hex digit follows); *base becomes 8, 10 or 16 when it was 0 */
static char *num_start(char *s, int *neg, int *base)
{
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    *neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if ((*base == 0 || *base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && digit(s[2]) < 16) {
        *base = 16;
        s += 2;
    } else if (*base == 0) *base = s[0] == '0' ? 8 : 10;
    return s;
}

/* strtol and strtoll as C says: out of range is ERANGE and the nearest
 * limit; no digits leave *end at s. The digits are summed as a negative
 * number, which reaches LONG_MIN on a two's complement machine too, and
 * the limit is checked before each step, so nothing overflows */
long strtol(char *s, char **end, int base)
{
    int neg, d, any = 0, over = 0;
    char *p;
    long v = 0, lim, cut, cutd;
    if (base < 0 || base == 1 || base > 36) { errno = EINVAL; if (end) *end = s; return 0; }
    p = num_start(s, &neg, &base);
    lim = neg ? LONG_MIN : -LONG_MAX;
    cut = lim / base;
    cutd = -(lim % base);
    for (; (d = digit(*p)) < base; p++) {
        any = 1;
        if (over || v < cut || (v == cut && d > cutd)) { over = 1; continue; }
        v = v * base - d;
    }
    if (end) *end = any ? p : s;
    if (over) { errno = ERANGE; return neg ? LONG_MIN : LONG_MAX; }
    return neg ? v : -v;
}

long long strtoll(char *s, char **end, int base)
{
    int neg, d, any = 0, over = 0;
    char *p;
    long long v = 0, lim, cut, cutd;
    if (base < 0 || base == 1 || base > 36) { errno = EINVAL; if (end) *end = s; return 0; }
    p = num_start(s, &neg, &base);
    lim = neg ? LLONG_MIN : -LLONG_MAX;
    cut = lim / base;
    cutd = -(lim % base);
    for (; (d = digit(*p)) < base; p++) {
        any = 1;
        if (over || v < cut || (v == cut && d > cutd)) { over = 1; continue; }
        v = v * base - d;
    }
    if (end) *end = any ? p : s;
    if (over) { errno = ERANGE; return neg ? LLONG_MIN : LLONG_MAX; }
    return neg ? v : -v;
}

/* strtoul: the digits modulo the word, as before (no ERANGE) */
unsigned long strtoul(char *s, char **end, int base)
{
    int neg, d, any = 0;
    char *p;
    long v = 0;
    if (base < 0 || base == 1 || base > 36) { errno = EINVAL; if (end) *end = s; return 0; }
    p = num_start(s, &neg, &base);
    for (; (d = digit(*p)) < base; p++) {
        any = 1;
        v = v * base + d;
    }
    if (end) *end = any ? p : s;
    return (unsigned long)(neg ? -v : v);
}

int atoi(char *s) { return (int)strtol(s, 0, 10); }
long atol(char *s) { return strtol(s, 0, 10); }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

static void (*exit_fns[8])(void);
static int nexit;

int atexit(void (*f)(void))
{
    if (nexit >= 8) return -1;
    exit_fns[nexit++] = f;
    return 0;
}

void __stdio_exit(void);               /* stdio.c */

void exit(int code)
{
    while (nexit > 0) exit_fns[--nexit]();
    __stdio_exit();                     /* every open stream, as C says, without waiting for locks */
    _exit(code);
}

void abort(void)
{
    __stdio_exit();
    raise(SIGABRT);                     /* this thread's: a handler runs here, the default dumps core */
    signal(SIGABRT, SIG_DFL);           /* a handler that returned: abort anyway, as C says */
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGABRT);
    sigprocmask(SIG_UNBLOCK, &s, 0);
    raise(SIGABRT);
    _exit(-6);
}

static void swapmem(char *a, char *b, size_t n)
{
    while (n-- > 0) { char t = *a; *a++ = *b; *b++ = t; }
}

void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    char *b = base;
    /* insertion sort for small arrays, quicksort otherwise */
    if (n < 2) return;
    if (n < 12) {
        for (size_t i = 1; i < n; i++)
            for (size_t j = i; j > 0 && cmp(b + (j - 1) * size, b + j * size) > 0; j--)
                swapmem(b + (j - 1) * size, b + j * size, size);
        return;
    }
    swapmem(b, b + (n / 2) * size, size);
    size_t last = 0;
    for (size_t i = 1; i < n; i++)
        if (cmp(b + i * size, b) < 0) { last++; swapmem(b + last * size, b + i * size, size); }
    swapmem(b, b + last * size, size);
    qsort(b, last, size, cmp);
    qsort(b + (last + 1) * size, n - last - 1, size, cmp);
}

static long seed = 12345;
int rand(void) { seed = (seed * 1103515245 + 12345) % RAND_MAX; if (seed < 0) seed = -seed; return (int)seed; }
void srand(int s) { seed = s; }

/* 64-bit conversions (rt64.c does the arithmetic) */
void __parse64(long long *d, char *s, char **end, long base);

unsigned long long strtoull(char *s, char **end, int base)
{
    long long v;
    __parse64(&v, s, end, base);
    return (unsigned long long)v;
}

long long atoll(char *s) { return strtoll(s, 0, 10); }
long long llabs(long long v) { return v < 0 ? -v : v; }
intmax_t strtoimax(char *s, char **end, int base) { return strtoll(s, end, base); }
uintmax_t strtoumax(char *s, char **end, int base) { return strtoull(s, end, base); }

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

static int word_at(char *s, char *w)
{
    int i;
    for (i = 0; w[i]; i++) if (lower(s[i]) != w[i]) return 0;
    return i;
}

/* strtod: decimal digits are converted exactly and rounded once by the
 * machine's fpconv.h, so a printed value reads back unchanged. v is a
 * double, or a float when !dbl. Beyond 800 significant digits the rest
 * only counts as "more than nothing": a last digit 1 stands for them,
 * which rounds the same (no tie between two binary doubles needs more
 * than 767 digits). A binary machine also reads C99's hexadecimal form
 * (0x1.8p3). */
static void from_dec(char *d, int nd, long dexp, int sign, int dbl, void *v)
{
    if (dbl) __fp_from_dec(d, nd, dexp, sign, (double *)v);
    else __fpf_from_dec(d, nd, dexp, sign, (float *)v);
}

#ifndef __trivm__
static char *scan_hex(char *p, int sign, int dbl, void *v)
{
    char hd[40];
    int nd = 0, digits = 0, point = 0, more = 0;
    long bexp = 0;
    for (;; p++) {
        int c = *p, h;
        if (c == '.' && !point) { point = 1; continue; }
        h = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (h < 0) break;
        digits = 1;
        if (nd == 0 && h == 0) { if (point) bexp -= 4; continue; }   /* leading zeros */
        if (nd < 32) { hd[nd++] = (char)c; if (point) bexp -= 4; }
        else { if (h) more = 1; if (!point) bexp += 4; }
    }
    if (!digits) return 0;
    if (more) { hd[nd++] = '1'; bexp -= 4; }      /* the sticky digit */
    if ((*p == 'p' || *p == 'P') && (p[1] >= '0' && p[1] <= '9' ||
        ((p[1] == '+' || p[1] == '-') && p[2] >= '0' && p[2] <= '9'))) {
        long ev = 0;
        int es = 1;
        p++;
        if (*p == '+' || *p == '-') { if (*p == '-') es = -1; p++; }
        while (*p >= '0' && *p <= '9') { if (ev < 100000000L) ev = ev * 10 + *p - '0'; p++; }
        bexp = bexp + es * ev;
    }
    if (dbl) __fp_from_hex(hd, nd, bexp, sign, (double *)v);
    else __fpf_from_hex(hd, nd, bexp, sign, (float *)v);
    return p;
}
#endif

static char *scan_real(char *s, int dbl, void *v)
{
    char dd[808];
    int nd = 0, sign = 1, any = 0, n, more = 0;
    long dexp = 0;
    char *p = s;
    if (dbl) *(double *)v = 0; else *(float *)v = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f' || *p == '\v') p++;
    if (*p == '+' || *p == '-') { if (*p == '-') sign = -1; p++; }
    if ((n = word_at(p, "infinity")) || (n = word_at(p, "inf"))) {
        from_dec("1", 1, 99999, sign, dbl, v);        /* overflows: an infinity */
        return p + n;
    }
    if ((n = word_at(p, "nan"))) {
        if (dbl) __fp_nan((double *)v); else __fpf_nan((float *)v);
        p = p + n;
        if (*p == '(') {                            /* NAN(n-char-sequence) */
            char *q = p + 1;
            while ((*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || *q == '_') q++;
            if (*q == ')') p = q + 1;
        }
        return p;
    }
#ifndef __trivm__
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        char *e = scan_hex(p + 2, sign, dbl, v);
        return e ? e : p + 1;                       /* "0x" alone: the 0 */
    }
#endif
    while (*p == '0') { p++; any = 1; }
    while (*p >= '0' && *p <= '9') {
        if (nd < 800) dd[nd++] = *p;
        else { dexp++; if (*p != '0') more = 1; }
        p++;
        any = 1;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (nd == 0 && *p == '0') dexp--;          /* leading zeros */
            else if (nd < 800) { dd[nd++] = *p; dexp--; }
            else if (*p != '0') more = 1;
            p++;
            any = 1;
        }
    }
    if (!any) return s;
    if (more) { dd[nd++] = '1'; dexp--; }          /* the sticky digit */
    if ((*p == 'e' || *p == 'E') && (p[1] >= '0' && p[1] <= '9' ||
        ((p[1] == '+' || p[1] == '-') && p[2] >= '0' && p[2] <= '9'))) {
        long ev = 0;
        int es = 1;
        p++;
        if (*p == '+' || *p == '-') { if (*p == '-') es = -1; p++; }
        while (*p >= '0' && *p <= '9') { if (ev < 1000000) ev = ev * 10 + *p - '0'; p++; }
        dexp = dexp + es * ev;
    }
    from_dec(dd, nd, dexp, sign, dbl, v);
    return p;
}

double strtod(char *s, char **end)
{
    double v;
    char *e = scan_real(s, 1, &v);
    if (end) *end = e;
    if (v == HUGE_VAL || v == -HUGE_VAL) {
        if (!word_at(s + strspn(s, " \t\n+-"), "inf")) errno = ERANGE;
    }
    return v;
}

float strtof(char *s, char **end)
{
    float v;
    char *e = scan_real(s, 0, &v);
    if (end) *end = e;
    return v;
}

long double strtold(char *s, char **end) { return strtod(s, end); }
double atof(char *s) { return strtod(s, 0); }

div_t div(int a, int b) { div_t r; r.quot = a / b; r.rem = a % b; return r; }
ldiv_t ldiv(long a, long b) { ldiv_t r; r.quot = a / b; r.rem = a % b; return r; }
intmax_t imaxabs(intmax_t j) { return j < 0 ? -j : j; }
imaxdiv_t imaxdiv(intmax_t a, intmax_t b) { imaxdiv_t r; r.quot = a / b; r.rem = a % b; return r; }
