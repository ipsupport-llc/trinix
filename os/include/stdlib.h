#ifndef _STDLIB_H
#define _STDLIB_H
#include <stddef.h>
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
void *reallocarray(void *p, size_t n, size_t size);
long long strtonum(const char *s, long long min, long long max, const char **errstr);
void free(void *p);
void exit(int code);
void abort(void);
int atoi(char *s);
long atol(char *s);
/* strtol, strtoll: a value out of range sets errno to ERANGE and gives
 * the nearest limit (LONG_MIN/LONG_MAX, LLONG_MIN/LLONG_MAX); with no
 * digits *end is s. strtoul and strtoull keep the digits modulo their
 * size and never set ERANGE */
long strtol(char *s, char **end, int base);
double strtod(char *s, char **end);
float strtof(char *s, char **end);
long double strtold(char *s, char **end);
double atof(char *s);
unsigned long strtoul(char *s, char **end, int base);
long long strtoll(char *s, char **end, int base);
unsigned long long strtoull(char *s, char **end, int base);
long long atoll(char *s);
long long llabs(long long v);
typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
typedef struct { long long quot, rem; } lldiv_t;
div_t div(int a, int b);
ldiv_t ldiv(long a, long b);
int abs(int v);
long labs(long v);
char *getenv(char *name);
int setenv(char *name, char *value, int overwrite);
int clearenv(void);
int unsetenv(char *name);
int putenv(char *s);
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
int system(char *cmd);
int daemon(int nochdir, int noclose);
int rand(void);
long random(void);
char *realpath(char *path, char *out);
int mkstemp(char *tmpl);
void srand(int seed);
int atexit(void (*f)(void));
#define RAND_MAX 1000000007
#endif
