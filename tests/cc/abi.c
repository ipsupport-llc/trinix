#include "t.h"
#include <stdarg.h>

/* the shapes of parameters and results the riscv64 register allocator
 * (tools/trc/rv64/alloc.c) and its prologue must keep: narrow and
 * unsigned parameters, float ones, more than eight, structs of up to 16
 * bytes and larger, a struct result through the hidden pointer,
 * variadic functions, a parameter whose address is taken, and leaf
 * functions (no frame) with a switch, a struct copy and a loop */

struct two { long a, b; };
struct big { long v[5]; };
struct small { int x; short y; char z; };

static long narrow(char c, unsigned char uc, short s, unsigned short us, int i, unsigned u, signed char sc)
{
    return c + uc * 3 + s * 5 + us * 7 + i * 11 + (long)u * 13 + sc * 17;
}

static long many(long a, int b, long c, char d, long e, long f, long g, long h, long i, int j, long k)
{
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i + 10 * j + 11 * k;
}

static double fl(float x, double y, int n, float z)
{
    double s = 0;
    for (int i = 0; i < n; i++) s += x * y + z;
    return s;
}

static long twosum(struct two t, long k) { return t.a * k + t.b; }

static struct two twoback(long a, long b) { struct two t; t.a = b; t.b = a; return t; }

static struct big bigback(long seed)
{
    struct big b;
    for (int i = 0; i < 5; i++) b.v[i] = seed + i * i;
    return b;
}

static long bigsum(struct big b, int skip)
{
    long s = 0;
    for (int i = 0; i < 5; i++) if (i != skip) s += b.v[i];
    return s;
}

static long smallmix(struct small s, char c) { return s.x * 100 + s.y * 10 + s.z + c; }

static long vsum(int n, ...)
{
    va_list ap;
    long t = 0;
    va_start(ap, n);
    for (int i = 0; i < n; i++) t = t * 3 + va_arg(ap, long);
    va_end(ap);
    return t;
}

static void bump(long *p) { *p += 7; }

static long addr(long x, int y)
{
    bump(&x);
    return x * 10 + y;
}

static int classify(int c)
{
    switch (c) {
    case 'a': return 1;
    case 'b': return 2;
    case 'z': return 26;
    case -5: return -5;
    default: return c & 7;
    }
}

static void copy(struct small *d, struct small *s, int k)
{
    struct small t = *s;
    t.x += k;
    *d = t;
}

static unsigned hashbytes(unsigned char *p, int n)
{
    unsigned h = 5381;
    for (int i = 0; i < n; i++) h = (h * 33 + p[i]) & 0xffffff;
    return h;
}

/* a value kept across calls next to ones that are not */
static long across(long a, long b)
{
    long keep = a * 7, t = b + 1;
    long r = classify((int)t);
    r += classify((int)(keep & 127));
    return keep + r + t;
}

int main(void)
{
    show("narrow", narrow((char)65, (unsigned char)200, (short)-300, (unsigned short)60000, -70000, 4000000u, (signed char)-100));
    show("many", many(1, -2, 3, 4, 5, 6, 7, 8, 9, 10, 11));
    show("fl", (long)(fl(1.5f, 2.25, 4, 0.5f) * 100 + 0.5));   /* ternary floats round 1.5 */
    struct two t = { 3, 4 };
    show("twosum", twosum(t, 5));
    struct two u = twoback(8, 9);
    show("twoback", u.a * 10 + u.b);
    struct big b = bigback(2);
    show("bigback", b.v[0] + b.v[4] * 100);
    show("bigsum", bigsum(b, 2));
    struct small s = { 12, 3, 4 };
    show("smallmix", smallmix(s, 1));
    show("vsum", vsum(4, 1L, 2L, 3L, 4L));
    show("addr", addr(5, 3));
    long k = 0;
    for (int c = -6; c < 130; c++) k = k * 3 % 1000003 + classify(c);
    show("classify", k);
    struct small d;
    copy(&d, &s, 30);
    show("copy", d.x * 100 + d.y * 10 + d.z);
    unsigned char bytes[40];
    for (int i = 0; i < 40; i++) bytes[i] = (unsigned char)(i * 3 + 7);     /* below 128: a tryte holds them too */
    show("hash", hashbytes(bytes, 40));
    show("across", across(9, 'a' - 1));
    return 0;
}
