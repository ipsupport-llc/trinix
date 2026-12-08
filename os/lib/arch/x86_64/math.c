/* math.c - libm for x86-64's IEEE binary64: the functions whose result
 * is exact (rounding to integers, remainders, scaling, sign and
 * min/max), by the bits of the operands; and cbrt and hypot, within
 * an ulp, with double-double steps. sqrt, sqrtf, fma and fmaf are
 * single instructions (fpu.tas); exp, log and pow are in mathexp.c, the
 * trigonometric and hyperbolic functions in mathtrig.c. */
#include "mathint.h"

double fabs(double x) { return dfrom(dabsb(x)); }

double copysign(double x, double y) { return dfrom(dabsb(x) | (dbits(y) & SIGN_BIT)); }

/* x without its fraction */
double trunc(double x)
{
    long e = dexpo(x) - 1023;
    if (e < 0) return dfrom(dbits(x) & SIGN_BIT);
    if (e >= 52) return x;
    unsigned long frac = MANT_MASK >> e;
    return dfrom(dbits(x) & ~frac);
}

double floor(double x)
{
    double t = trunc(x);
    return dneg(x) && t != x ? t - 1 : t;
}

double ceil(double x)
{
    double t = trunc(x);
    return !dneg(x) && t != x ? t + 1 : t;
}

/* halfway cases away from zero */
double round(double x)
{
    double t = trunc(x), d = x - t;
    if (d >= 0.5) return t + 1;
    if (d <= -0.5) return t - 1;
    return t;
}

/* halfway cases to even: adding 2^52 drops the fraction, rounding */
double rint(double x)
{
    double a = fabs(x), two52 = 4503599627370496.0;
    if (!(a < two52)) return x;
    a = (a + two52) - two52;
    return copysign(a, x);
}

double nearbyint(double x) { return rint(x); }
long lround(double x) { return (long)round(x); }
long lrint(double x) { return (long)rint(x); }

/* a finite nonzero |x| as m * 2^(e - 1075), 2^52 <= m < 2^53 */
static void unpack(double x, unsigned long *m, long *e)
{
    unsigned long b = dabsb(x);
    *e = (long)(b >> 52);
    *m = b & MANT_MASK;
    if (*e) { *m |= 1UL << 52; return; }
    *e = 1;
    while (*m < 1UL << 52) { *m <<= 1; *e = *e - 1; }
}

/* m * 2^(e - 1075) as a double (exact: m < 2^53, the result fits) */
static double pack(unsigned long m, long e)
{
    if (m == 0) return 0;
    while (m < 1UL << 52) { m <<= 1; e--; }
    if (e >= 1) return dfrom((unsigned long)e << 52 | (m & MANT_MASK));
    return dfrom(m >> (1 - e));                 /* a subnormal: the bits shifted out are 0 */
}

/* |x| mod |y| for finite x and nonzero finite y, by long division of
 * the mantissas; *q gets the quotient's lowest bit */
static double rem_core(double x, double y, int *q)
{
    unsigned long mx, my;
    long ex, ey;
    *q = 0;
    if (dabsb(x) < dabsb(y)) return fabs(x);
    unpack(x, &mx, &ex);
    unpack(y, &my, &ey);
    for (; ex > ey; ex--) {
        if (mx >= my) mx -= my;
        mx <<= 1;
    }
    if (mx >= my) { mx -= my; *q = 1; }
    return pack(mx, ey);
}

double fmod(double x, double y)
{
    int q;
    if (disnan(x) || disnan(y)) return x + y;
    if (disinf(x) || y == 0) return (x * y) / (x * y);
    if (disinf(y) || x == 0) return x;
    double r = rem_core(x, y, &q);
    return dneg(x) ? -r : r;
}

/* x - n y, n the nearest integer to x / y (ties to even) */
double remainder(double x, double y)
{
    int q;
    if (disnan(x) || disnan(y)) return x + y;
    if (disinf(x) || y == 0) return (x * y) / (x * y);
    if (disinf(y) || x == 0) return x;
    double r = rem_core(x, y, &q), ay = fabs(y), d = ay - r;
    if (r > d || (r == d && q)) r = -d;
    return dneg(x) ? -r : r;
}

double modf(double x, double *ip)
{
    if (disnan(x)) { *ip = x; return x; }
    double t = trunc(x);
    *ip = t;
    if (disinf(x)) return copysign(0, x);
    return copysign(x - t, x);
}

double frexp(double x, int *e)
{
    *e = 0;
    if (x == 0 || disnan(x) || disinf(x)) return x;
    long k = 0;
    if (dexpo(x) == 0) { x = x * 18014398509481984.0; k = -54; }   /* 2^54 */
    k += dexpo(x) - 1022;
    *e = (int)k;
    return dfrom((dbits(x) & ~EXP_MASK) | 1022UL << 52);
}

/* x * 2^n, rounded once */
double ldexp(double x, int n)
{
    if (x == 0 || disnan(x) || disinf(x)) return x;
    long k = n, e;
    if (dexpo(x) == 0) { x = x * 18014398509481984.0; k -= 54; }
    e = dexpo(x) - 1023 + k;                    /* the result's exponent */
    if (e > 1023) return x * 8.9884656743115795e307 * 8.9884656743115795e307;   /* 2^1023: overflow */
    if (e >= -1022) return dfrom((dbits(x) & ~EXP_MASK) | (unsigned long)(e + 1023) << 52);
    x = dfrom((dbits(x) & ~EXP_MASK) | 1023UL << 52);          /* [1, 2) */
    if (e < -1200) return x * 2.2250738585072014e-308 * 1.0e-100;   /* underflow to 0 */
    return x * pow2(e + 600) * pow2(-600);
}

double scalbn(double x, int n) { return ldexp(x, n); }

double fmin(double a, double b)
{
    if (disnan(a)) return b;
    if (disnan(b)) return a;
    if (a == b) return dfrom(dbits(a) | dbits(b));     /* -0 below +0 */
    return a < b ? a : b;
}

double fmax(double a, double b)
{
    if (disnan(a)) return b;
    if (disnan(b)) return a;
    if (a == b) return dfrom(dbits(a) & dbits(b));
    return a > b ? a : b;
}

double fdim(double a, double b)
{
    if (disnan(a) || disnan(b)) return a + b;
    return a > b ? a - b : 0;
}

/* the cube root: Newton's iteration from a linear guess, then one step
 * with the residual computed exactly */
double cbrt(double x)
{
    double a, m, y, ph, pe, c, ce, d;
    long e, k = 0, q, rr;
    if (disnan(x) || disinf(x) || x == 0) return x + x;
    a = fabs(x);
    if (dexpo(a) == 0) { a = a * 18014398509481984.0; k = -18; }    /* 2^54 */
    e = dexpo(a) - 1023;
    rr = e % 3;
    if (rr < 0) rr += 3;
    q = (e - rr) / 3;
    m = dfrom((dbits(a) & MANT_MASK) | (unsigned long)(1023 + rr) << 52);   /* [1, 8) */
    y = 1 + (m - 1) / 7;
    for (int i = 0; i < 6; i++) y = (2 * y + m / (y * y)) / 3;
    two_prod(y, y, &ph, &pe);
    two_prod(y, ph, &c, &ce);
    ce += y * pe;
    d = (c - m) + ce;
    y = y - d / (3 * y * y);
    y = y * pow2(q + k);
    return dneg(x) ? -y : y;
}

double hypot(double x, double y)
{
    double a = fabs(x), b = fabs(y), t, sc = 1, p1, e1, p2, e2, sh, sl, rh, rl;
    if (disinf(x) || disinf(y)) return 1.0e300 * 1.0e300;
    if (disnan(x) || disnan(y)) return x + y;
    if (a < b) { t = a; a = b; b = t; }
    if (b == 0) return a;
    if (dexpo(a) > 1023 + 500) { a = a * pow2(-600); b = b * pow2(-600); sc = pow2(600); }
    else if (dexpo(a) < 1023 - 500) { a = a * pow2(600); b = b * pow2(600); sc = pow2(-600); }
    two_prod(a, a, &p1, &e1);
    two_prod(b, b, &p2, &e2);
    two_sum(p1, p2, &sh, &sl);
    sl += e1 + e2;
    dd_sqrt(sh, sl, &rh, &rl);
    return (rh + rl) * sc;
}

/* float: the double result is exact, or rounded once to float */
float fabsf(float x) { return (float)fabs(x); }
float floorf(float x) { return (float)floor(x); }
float ceilf(float x) { return (float)ceil(x); }
float truncf(float x) { return (float)trunc(x); }
float roundf(float x) { return (float)round(x); }
float fmodf(float x, float y) { return (float)fmod(x, y); }
