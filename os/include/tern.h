/* tern.h - the machine's ternary operations under portable names
 * (docs/ARCH.md step C3). A value is a word of 27 balanced trits,
 * trit i of x being x's i-th balanced-ternary digit:
 *
 *   t_sum(x)            the sum of x's 27 trits
 *   t_dot(a, b)         sum of a_i * b_i over the 27 trit pairs
 *   t_mul(a, b)         tritwise product (ternary xnor)
 *   t_min(a, b)         tritwise minimum (ternary and)
 *   t_max(a, b)         tritwise maximum (ternary or)
 *   t_shl(x, n)         x shifted by n trits; n < 0 shifts right,
 *                       rounding (the dropped trits are balanced)
 *   t_ext(x, pos, len)  the trit field pos..pos+len-1 of x
 *   t_ins(x, v, pos, len)  x with that field replaced by v's low trits
 *
 * pos and len are constants with 0 <= pos, 1 <= len, pos + len <= 27.
 * On trivm each is one instruction (the builtins of docs/TOOLCHAIN.md);
 * elsewhere they are the plain C below: exact, the same integers as
 * trivm's for every word, and slow (a loop over the trits). The C
 * needs a long of at least 43 bits (3^27 < 2^43): an LP64 machine.
 * tests/arch/tern.sh checks it on the host. */
#ifndef _TERN_H
#define _TERN_H

#if defined(__trivm__)
#include "arch/trivm/tern.h"
#else

#define T_TRITS 27

static inline long t__p3(int k)          /* 3^k, 0 <= k <= 27 */
{
    long p = 1;
    while (k-- > 0) p *= 3;
    return p;
}

static inline long t__bmod(long v, long m)   /* v mod m in -(m-1)/2..(m-1)/2 */
{
    long r = v % m, h = (m - 1) / 2;
    if (r > h) r -= m;
    else if (r < -h) r += m;
    return r;
}

/* the word x is: its low 27 balanced trits */
static inline long t__word(long x)
{
    long r = x % 7625597484987L;       /* 3^27 */
    if (r > 3812798742493L) r -= 7625597484987L;
    else if (r < -3812798742493L) r += 7625597484987L;
    return r;
}

/* one balanced digit: *d is x's low trit, the result is (x - *d) / 3
 * (one division: the remainder of truncating division, adjusted).
 * Stepping 27 times gives the low 27 trits of any x, wrapped or not. */
static inline long t__step(long x, long *d)
{
    long q = x / 3, r = x - 3 * q;
    if (r == 2) { r = -1; q++; }
    else if (r == -2) { r = 1; q--; }
    *d = r;
    return q;
}

/* op 0: product, 1: minimum, 2: maximum, of each trit pair */
static inline long t__wise(long a, long b, int op)
{
    long r = 0, p = 1;
    for (int i = 0; i < T_TRITS; i++, p *= 3) {
        long x, y;
        a = t__step(a, &x);
        b = t__step(b, &y);
        r += (op == 0 ? x * y : op == 1 ? (x < y ? x : y) : (x > y ? x : y)) * p;
    }
    return r;
}

static inline long t_mul(long a, long b) { return t__wise(a, b, 0); }
static inline long t_min(long a, long b) { return t__wise(a, b, 1); }
static inline long t_max(long a, long b) { return t__wise(a, b, 2); }

static inline long t_dot(long a, long b)
{
    long s = 0;
    for (int i = 0; i < T_TRITS; i++) {
        long x, y;
        a = t__step(a, &x);
        b = t__step(b, &y);
        s += x * y;
    }
    return s;
}

static inline long t_sum(long x)
{
    long s = 0;
    for (int i = 0; i < T_TRITS; i++) {
        long d;
        x = t__step(x, &d);
        s += d;
    }
    return s;
}

static inline long t_shl(long x, long n)
{
    if (n >= T_TRITS || n <= -T_TRITS) return 0;
    if (n > 0) {
        long hi = t__p3(T_TRITS - (int)n);   /* the trits that stay */
        return t__bmod(x, hi) * (7625597484987L / hi);
    }
    if (n < 0) {                             /* drop -n balanced trits */
        long d;
        for (long i = 0; i < -n; i++) x = t__step(x, &d);
        return t__bmod(x, t__p3(T_TRITS - (int)-n));
    }
    return t__word(x);
}

static inline long t_ext(long x, int pos, int len)
{
    long d;
    for (int i = 0; i < pos; i++) x = t__step(x, &d);
    return len >= T_TRITS ? t__word(x) : t__bmod(x, t__p3(len));
}

static inline long t_ins(long x, long v, int pos, int len)
{
    long f = len >= T_TRITS ? t__word(v) : t__bmod(v, t__p3(len));
    x = t__word(x);
    return x + (f - t_ext(x, pos, len)) * t__p3(pos);
}

#endif
#endif
