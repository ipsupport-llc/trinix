/* mathint.h - what riscv64's libm files share (math.c, mathexp.c,
 * mathtrig.c): the bits of a double, powers of two, and double-double
 * arithmetic (a value as hi + lo, |lo| <= ulp(hi) / 2), with fma() for
 * exact products. Every function is static: each file gets its copy.
 *
 * The constants of the libm files were computed with Python's decimal
 * module (series for ln 2, pi, exp, atan; 120 to 600 digits), rounded
 * to the nearest double and written with 17 significant digits
 * (mathgen.py prints them). */
#ifndef MATHINT_H
#define MATHINT_H
#include <math.h>

union dbits { double d; unsigned long u; long s; };

static unsigned long dbits(double x)
{
    union dbits b;
    b.d = x;
    return b.u;
}

static double dfrom(unsigned long u)
{
    union dbits b;
    b.u = u;
    return b.d;
}

#define SIGN_BIT  0x8000000000000000UL
#define EXP_MASK  0x7ff0000000000000UL
#define MANT_MASK 0x000fffffffffffffUL

/* the biased exponent field (0..2047) and the absolute value's bits */
static long dexpo(double x) { return (long)(dbits(x) >> 52 & 2047); }
static unsigned long dabsb(double x) { return dbits(x) & ~SIGN_BIT; }
static int dneg(double x) { return dbits(x) >> 63 != 0; }
static int disnan(double x) { return dabsb(x) > EXP_MASK; }
static int disinf(double x) { return dabsb(x) == EXP_MASK; }

/* 2^n for -1022 <= n <= 1023 */
static double pow2(long n) { return dfrom((unsigned long)(n + 1023) << 52); }

/* y * 2^n rounded once: the first steps are exact */
static double scale2(double y, long n)
{
    while (n > 1023) {
        y = y * pow2(1023);
        n -= 1023;
        if (n > 1023 && disinf(y)) return y;
    }
    while (n < -1022) {
        if (n >= -1022 - 600) { y = y * pow2(n + 600); return y * pow2(-600); }
        y = y * pow2(-600);
        n += 600;
    }
    return y * pow2(n);
}

/* s + e = a + b exactly */
static void two_sum(double a, double b, double *s, double *e)
{
    double t = a + b, bb = t - a;
    *e = (a - (t - bb)) + (b - bb);
    *s = t;
}

/* the same when |a| >= |b| (or a == 0) */
static void fast_sum(double a, double b, double *s, double *e)
{
    double t = a + b;
    *e = b - (t - a);
    *s = t;
}

/* p + e = a * b exactly */
static void two_prod(double a, double b, double *p, double *e)
{
    *p = a * b;
    *e = fma(a, b, -*p);
}

/* (rh, rl) = (ah, al) * (bh, bl) */
static void dd_mul(double ah, double al, double bh, double bl, double *rh, double *rl)
{
    double p, e;
    two_prod(ah, bh, &p, &e);
    e = e + (ah * bl + al * bh);
    fast_sum(p, e, rh, rl);
}

/* (rh, rl) = (ah, al) + (bh, bl) */
static void dd_add(double ah, double al, double bh, double bl, double *rh, double *rl)
{
    double s, e;
    two_sum(ah, bh, &s, &e);
    e = e + (al + bl);
    fast_sum(s, e, rh, rl);
}

/* (rh, rl) = (ah, al) / (bh, bl) */
static void dd_div(double ah, double al, double bh, double bl, double *rh, double *rl)
{
    double q = ah / bh, r;
    r = fma(-q, bh, ah);
    r = (r + al) - q * bl;
    fast_sum(q, r / bh, rh, rl);
}

/* (rh, rl) = sqrt((ah, al)), ah > 0 */
static void dd_sqrt(double ah, double al, double *rh, double *rl)
{
    double s = sqrt(ah), d;
    d = fma(-s, s, ah) + al;
    fast_sum(s, d / (2 * s), rh, rl);
}

/* the Horner sum c[0] + x c[1] + ... + x^(n-1) c[n-1] */
static double poly(double x, const double *c, int n)
{
    double s = c[n - 1];
    for (int i = n - 2; i >= 0; i--) s = s * x + c[i];
    return s;
}
#endif
