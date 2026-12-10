/* fpconv.c - x86-64's side of libc's float conversions (os/lib/fpconv.h,
 * docs/ARCH.md step C4): IEEE binary64 and binary32, converted exactly
 * by tools/trc/bfconv.c (the code trc folds constants with), the
 * hexadecimal digits of printf's %a and strtod's 0x form, and math.h's
 * signbit and fpclassify. */
#include <math.h>
#include "../../fpconv.h"

void __bf_from_dec(char *d, int nd, long dexp, int sign, int dbl, long *lo, long *hi);
void __bf_from_hex(char *h, int nd, long bexp, int sign, int dbl, long *lo, long *hi);
int __bf_digits(long lo, long hi, int dbl, int mode, int nd, char *out, long *dexp, int *sign);
long __bf_digits_len(long lo, long hi, int dbl, int mode, int nd);

#define P32 4294967296UL

/* a double's bits as limbs of 32 bits */
static void limbs(double *v, long *lo, long *hi)
{
    unsigned long u = *(unsigned long *)v;
    *lo = (long)(u % P32);
    *hi = (long)(u / P32);
}

int __fp_digits(double *v, int mode, int nd, char *out, long *dexp, int *sign)
{
    long lo, hi;
    limbs(v, &lo, &hi);
    return __bf_digits(lo, hi, 1, mode, nd, out, dexp, sign);
}

long __fp_digits_len(double *v, int mode, int nd)
{
    long lo, hi;
    limbs(v, &lo, &hi);
    return __bf_digits_len(lo, hi, 1, mode, nd);
}

void __fp_from_dec(char *d, int nd, long dexp, int sign, double *v)
{
    long lo, hi;
    __bf_from_dec(d, nd, dexp, sign, 1, &lo, &hi);
    *(unsigned long *)v = (unsigned long)hi * P32 + (unsigned long)lo;
}

void __fpf_from_dec(char *d, int nd, long dexp, int sign, float *v)
{
    long lo, hi;
    __bf_from_dec(d, nd, dexp, sign, 0, &lo, &hi);
    *(unsigned int *)v = (unsigned int)lo;
}

void __fp_from_hex(char *h, int nd, long bexp, int sign, double *v)
{
    long lo, hi;
    __bf_from_hex(h, nd, bexp, sign, 1, &lo, &hi);
    *(unsigned long *)v = (unsigned long)hi * P32 + (unsigned long)lo;
}

void __fpf_from_hex(char *h, int nd, long bexp, int sign, float *v)
{
    long lo, hi;
    __bf_from_hex(h, nd, bexp, sign, 0, &lo, &hi);
    *(unsigned int *)v = (unsigned int)lo;
}

void __fp_nan(double *v) { *(unsigned long *)v = 0x7ff8000000000000UL; }
void __fpf_nan(float *v) { *(unsigned int *)v = 0x7fc00000U; }

/* %a: "1.hhhp+d" for a finite nonzero *v, prec hex digits after the
 * point (all that are needed when prec < 0), rounded half to even; a
 * subnormal is normalized first. out gets the text after "0x" and the
 * sign; returns its length. */
int __fp_hex(double *v, int prec, int upper, char *out)
{
    unsigned long u = *(unsigned long *)v, m;
    long e = (long)(u / 0x10000000000000UL % 2048);
    char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0, nd = 13, i;
    m = u % 0x10000000000000UL;
    if (e == 0 && m == 0) e = 1023;                      /* zero: 0x0p+0 */
    else if (e == 0) {                                   /* subnormal */
        e = 1;
        while (m < 0x10000000000000UL) { m = m * 2; e--; }
        m = m - 0x10000000000000UL;
    }
    int lead = (u * 2 == 0) ? 0 : 1;
    if (prec >= 0 && prec < 13) {                        /* round to prec digits */
        unsigned long unit = 1, half, rest;
        for (i = 0; i < 13 - prec; i++) unit = unit * 16;
        half = unit / 2;
        rest = m % unit;
        m = m - rest;
        if (rest > half || (rest == half && (m / unit) % 2 == 1)) m = m + unit;
        if (m >= 0x10000000000000UL) { m = m - 0x10000000000000UL; lead++; }
        nd = prec;
    } else if (prec < 0) {
        while (nd > 0 && m % 16 == 0) { m = m / 16; nd--; }
        for (i = nd; i < 13; i++) m = m * 16;
    }
    out[n++] = (char)('0' + lead);
    if (nd > 0) out[n++] = '.';
    for (i = 0; i < nd; i++) {
        out[n++] = dig[m / 0x1000000000000UL % 16];
        m = m % 0x1000000000000UL * 16;
    }
    for (i = 13; i < prec; i++) out[n++] = '0';
    out[n++] = upper ? 'P' : 'p';
    e = (u * 2 == 0) ? 0 : e - 1023;
    out[n++] = e < 0 ? '-' : '+';
    if (e < 0) e = -e;
    char t[8];
    int k = 0;
    do { t[k++] = (char)('0' + e % 10); e = e / 10; } while (e);
    while (k > 0) out[n++] = t[--k];
    out[n] = 0;
    return n;
}

int __signbit(double x) { return *(unsigned long *)&x / 0x8000000000000000UL != 0; }

int __fpclassify(double x)
{
    unsigned long u = *(unsigned long *)&x % 0x8000000000000000UL;
    if (u >= 0x7ff0000000000000UL) return u > 0x7ff0000000000000UL ? FP_NAN : FP_INFINITE;
    if (u == 0) return FP_ZERO;
    return u < 0x10000000000000UL ? FP_SUBNORMAL : FP_NORMAL;
}
