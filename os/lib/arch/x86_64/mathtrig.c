/* mathtrig.c - riscv64 libm: sin, cos, tan and their inverses, within
 * 1 ulp (the hyperbolic functions are in mathexp.c, next to exp and
 * log).
 *
 * Argument reduction: x = q pi/2 + r, |r| <= pi/4, for any finite x.
 * The integer M (53 bits) of |x| = M 2^E is multiplied by a 280-bit
 * window of the bits of 2/pi chosen by E (the bits before it only add
 * multiples of 8 to x 2/pi), in 28-bit limbs; the product's integer
 * part gives q and its fraction, rounded to the nearest, r / (pi/2) as
 * a double-double. That is enough for the doubles closest to a
 * multiple of pi/2 (about 2^-61 away).
 * Kernels: the Taylor series of sin and cos to r^19 on the reduced
 * range, as double-doubles; tan is their quotient.
 * atan: u in [0, 1] (else pi/2 - atan(1/u)), c = j/16 nearest to u,
 * atan u = atan c + atan((u - c) / (1 + u c)), the series to v^13 for
 * |v| <= 1/32, atan(j/16) from a table. asin and acos go through
 * atan of a double-double quotient. */
#include "mathint.h"

#define PIO2H 1.5707963267948966
#define PIO2L 6.123233995736766e-17
#define PIH 3.1415926535897931
#define PIL 1.2246467991473532e-16
#define PIO4H 0.78539816339744828
#define PIO4L 3.061616997868383e-17
#define TPIO4H 2.3561944901923448
#define TPIO4L 9.1848509936051484e-17
#define TINYX 7.450580596923828125e-9          /* 2^-27 */

/* the bits of 2/pi after the point, 28 at a time */
static long twoopi[50] = {
    170891318, 240010261, 44024437, 131200308, 232525238, 43358524, 70845471,
    240214955, 233552982, 28779630, 61088989, 48236105, 49193117, 26352894,
    31371723, 19507006, 243802975, 86948676, 139368903, 2536543, 132387737,
    30816643, 87269193, 210001803, 199201411, 186644631, 268296281, 135261999,
    18396576, 174923629, 57142514, 130746807, 83125238, 111042538, 47665787,
    180874213, 253211600, 121239434, 86584998, 201023409, 33084880, 139854640,
    74434486, 195817679, 197265839, 70655401, 238622229, 249961224, 106534997,
    253010024
};

/* sin r = r + r^3 (-1/3! + r^2 / 5! - ... - r^16 / 19!) */
static double sinc[9] = {
    -0.16666666666666666, 0.0083333333333333332, -0.00019841269841269841,
    2.7557319223985893e-06, -2.505210838544172e-08, 1.6059043836821613e-10,
    -7.6471637318198164e-13, 2.8114572543455206e-15, -8.2206352466243295e-18
};

/* cos r = 1 - r^2 / 2 + r^4 (1/4! - r^2 / 6! + ... - r^14 / 18!) */
static double cosc[8] = {
    0.041666666666666664, -0.0013888888888888889, 2.4801587301587302e-05,
    -2.7557319223985888e-07, 2.08767569878681e-09, -1.1470745597729725e-11,
    4.7794773323873853e-14, -1.5619206968586225e-16
};

/* atan v = v + v^3 (-1/3 + v^2 / 5 - ... + v^10 / 13) */
static double atanc[6] = {
    -0.33333333333333331, 0.20000000000000001, -0.14285714285714285,
    0.1111111111111111, -0.090909090909090912, 0.076923076923076927
};

/* atan(j / 16), j = 0..16, as hi, lo */
static double atantab[34] = {
    0.0, 0.0,
    0.06241880999595735, -1.5490756308295046e-18,
    0.12435499454676144, -3.1253241424539383e-18,
    0.18534794999569476, 4.180692268843079e-18,
    0.24497866312686414, 1.0698755618734451e-17,
    0.30288486837497142, -1.1010827903001369e-17,
    0.35877067027057225, -2.4623815582638635e-17,
    0.41241044159738732, -1.5876522277706891e-17,
    0.46364760900080609, 2.2698777452961687e-17,
    0.51238946031073773, -2.5462781472855804e-17,
    0.55859931534356244, -5.4556305485916264e-18,
    0.60228734613496415, 2.9504307372284023e-17,
    0.64350110879328437, 1.5834785051444286e-17,
    0.68231655487474807, 6.9432236715600077e-18,
    0.71882999962162453, -2.1478388444456983e-17,
    0.75315128096219441, -2.4256934659182068e-17,
    0.78539816339744828, 3.061616997868383e-17
};

#define LIMB 268435456UL                         /* 2^28 */

/* x = q pi/2 + (rh + rl), |r| <= pi/4 (a little more by rounding); the
 * quadrant q in 0..3. x finite. */
static int reduce(double x, double *rh, double *rl)
{
    unsigned long b = dabsb(x), m, p[13], w[10], f[13];
    long e, c0, s, i, L, off;
    int q, neg = 0;
    if (b <= dabsb(PIO4H)) { *rh = x; *rl = 0; return 0; }
    e = (long)(b >> 52);
    m = (b & MANT_MASK) | 1UL << 52;
    e = e - 1075;                                /* |x| = m 2^e */
    c0 = (e - 3) / 28;
    if (e < 3) c0 = 0;
    for (i = 0; i < 10; i++) w[i] = (unsigned long)twoopi[c0 + 9 - i];
    for (i = 0; i < 13; i++) p[i] = 0;
    for (i = 0; i < 10; i++) {
        p[i] += (m % LIMB) * w[i];
        p[i + 1] += (m / LIMB) * w[i];
        p[i + 1] += p[i] / LIMB;
        p[i] = p[i] % LIMB;
    }
    for (i = 10; i < 12; i++) { p[i + 1] += p[i] / LIMB; p[i] = p[i] % LIMB; }
    s = 28 * c0 + 280 - e;                       /* bits after the point */
    L = s / 28;
    off = s % 28;
    q = (int)(((p[L] >> off) + (p[L + 1] << (28 - off))) % 4);
    for (i = 0; i < L; i++) f[i] = p[i];
    f[L] = p[L] % (1UL << off);
    /* round to the nearest: a fraction of 1/2 or more counts from 1 */
    if ((off ? f[L] >> (off - 1) : f[L - 1] >> 27) & 1) {
        q = (q + 1) % 4;
        neg = 1;
        unsigned long borrow = 0;
        for (i = 0; i <= L; i++) {               /* f = 2^s - f */
            unsigned long top = i < L ? LIMB : 1UL << off;
            unsigned long v = top - f[i] - borrow;
            if (f[i] + borrow == 0) { v = 0; borrow = 0; }
            else borrow = 1;
            f[i] = v % top;
        }
    }
    /* the fraction as a double-double, from its top limb down */
    double fh = 0, fl = 0, t;
    for (i = L; i >= 0; i--) {
        t = (double)f[i] * pow2(28 * i - s);
        dd_add(fh, fl, t, 0, &fh, &fl);
    }
    dd_mul(fh, fl, PIO2H, PIO2L, rh, rl);
    if (neg) { *rh = -*rh; *rl = -*rl; }
    if (dneg(x)) { *rh = -*rh; *rl = -*rl; q = (4 - q) % 4; }
    return q;
}

/* sin(rh + rl) as hi + *lo: r^3 times the series' sum as double-doubles,
 * its first coefficient -1/6 as one too */
static double sin_k(double rh, double rl, double *lo)
{
    double zh, ze, th, te, sh, sl, h, l;
    two_prod(rh, rh, &zh, &ze);
    two_prod(rh, zh, &th, &te);
    te += rh * ze;                               /* r^3 */
    fast_sum(sinc[0], zh * poly(zh, sinc + 1, 8), &sh, &sl);
    sl += -9.2518585385429707e-18;               /* -1/6 - sinc[0] */
    dd_mul(th, te, sh, sl, &th, &te);
    two_sum(rh, th, &h, &l);
    l = l + (te + (rl - rl * zh * 0.5));
    fast_sum(h, l, &h, lo);
    return h;
}

/* cos(rh + rl) as hi + *lo */
static double cos_k(double rh, double rl, double *lo)
{
    double zh, ze, hz, w, e, h;
    two_prod(rh, rh, &zh, &ze);
    hz = 0.5 * zh;
    w = 1 - hz;
    e = (1 - w) - hz;
    e = e + (zh * zh * poly(zh, cosc, 8) - (0.5 * ze + rh * rl));
    fast_sum(w, e, &h, lo);
    return h;
}

double sin(double x)
{
    double rh, rl, h, l;
    if (disnan(x) || disinf(x)) return x - x;
    if (fabs(x) < TINYX) return x;
    int q = reduce(x, &rh, &rl);
    h = q % 2 ? cos_k(rh, rl, &l) : sin_k(rh, rl, &l);
    h = h + l;
    return q >= 2 ? -h : h;
}

double cos(double x)
{
    double rh, rl, h, l;
    if (disnan(x) || disinf(x)) return x - x;
    if (fabs(x) < TINYX) return 1;
    int q = reduce(x, &rh, &rl);
    h = q % 2 ? sin_k(rh, rl, &l) : cos_k(rh, rl, &l);
    h = h + l;
    return q == 1 || q == 2 ? -h : h;
}

double tan(double x)
{
    double rh, rl, sh, sl, ch, cl, h, l;
    if (disnan(x) || disinf(x)) return x - x;
    if (fabs(x) < TINYX) return x;
    int q = reduce(x, &rh, &rl);
    sh = sin_k(rh, rl, &sl);
    ch = cos_k(rh, rl, &cl);
    if (q % 2) { dd_div(ch, cl, sh, sl, &h, &l); return -(h + l); }
    dd_div(sh, sl, ch, cl, &h, &l);
    return h + l;
}

/* atan(uh + ul) as hi + *lo, for 0 <= u <= 1 */
static double atan_dd(double uh, double ul, double *lo)
{
    long j = (long)(uh * 16 + 0.5);
    double c = (double)j / 16, vh = uh, vl = ul, h, e, ph, pe, dh, dl, nh, nl;
    if (j) {
        two_sum(uh - c, ul, &nh, &nl);           /* uh - c is exact */
        two_prod(uh, c, &ph, &pe);
        two_sum(1, ph, &dh, &dl);
        dl += pe + ul * c;
        dd_div(nh, nl, dh, dl, &vh, &vl);
    }
    double tail = vh * vh * vh * poly(vh * vh, atanc, 6);
    two_sum(atantab[2 * j], vh, &h, &e);
    e = e + (atantab[2 * j + 1] + vl + tail);
    fast_sum(h, e, &h, lo);
    return h;
}

/* the angle in [0, pi/2] whose tangent is n / d (positive, finite, not
 * both 0), as hi + *lo */
static double atanq(double nh, double nl, double dh, double dl, double *lo)
{
    double uh, ul, h, l, s, e;
    if (nh <= dh) {
        dd_div(nh, nl, dh, dl, &uh, &ul);
        return atan_dd(uh, ul, lo);
    }
    dd_div(dh, dl, nh, nl, &uh, &ul);
    h = atan_dd(uh, ul, &l);
    two_sum(PIO2H, -h, &s, &e);
    e = e + (PIO2L - l);
    fast_sum(s, e, &s, lo);
    return s;
}

/* pi - (h + l) */
static double pi_minus(double h, double l, double *lo)
{
    double s, e;
    two_sum(PIH, -h, &s, &e);
    e = e + (PIL - l);
    fast_sum(s, e, &s, lo);
    return s;
}

double atan(double x)
{
    double h, l;
    if (disnan(x)) return x + x;
    if (disinf(x)) return dneg(x) ? -PIO2H - PIO2L : PIO2H + PIO2L;
    if (fabs(x) < TINYX) return x;
    h = atanq(fabs(x), 0, 1, 0, &l);
    h = h + l;
    return dneg(x) ? -h : h;
}

double atan2(double y, double x)
{
    double a = fabs(y), b = fabs(x), h, l;
    int ny = dneg(y);
    if (disnan(x) || disnan(y)) return x + y;
    if (y == 0) {
        if (!dneg(x)) return y;                  /* +0 and x > 0 */
        h = PIH + PIL;
    } else if (x == 0 || (disinf(y) && !disinf(x))) h = PIO2H + PIO2L;
    else if (disinf(x)) {
        if (disinf(y)) h = dneg(x) ? TPIO4H + TPIO4L : PIO4H + PIO4L;
        else h = dneg(x) ? PIH + PIL : 0;
    } else if (dexpo(a) < dexpo(b) - 60) {       /* |y/x| < 2^-59 */
        h = a / b;
        if (dneg(x)) { h = pi_minus(h, 0, &l); h = h + l; }
    } else if (dexpo(b) < dexpo(a) - 60) {       /* |x/y| < 2^-59 */
        h = b / a;
        h = dneg(x) ? PIO2H + (PIO2L + h) : PIO2H + (PIO2L - h);
    } else {
        if (dexpo(b) == 0 || dexpo(a) == 0) {    /* subnormals: both up */
            a = a * 18014398509481984.0;
            b = b * 18014398509481984.0;
        }
        long k = dexpo(b) - 1023;                /* now both are normal, near */
        a = scale2(a, -k);                       /* exact */
        b = scale2(b, -k);
        h = atanq(a, 0, b, 0, &l);
        if (dneg(x)) h = pi_minus(h, l, &l);
        h = h + l;
    }
    return ny ? -h : h;
}

/* the double-double sqrt(1 - a^2), 0 <= a < 1 */
static void cosside(double a, double *sh, double *sl)
{
    double ph, pe, dh, dl;
    two_prod(a, a, &ph, &pe);
    two_sum(1, -ph, &dh, &dl);
    dl -= pe;
    fast_sum(dh, dl, &dh, &dl);
    dd_sqrt(dh, dl, sh, sl);
}

double asin(double x)
{
    double a = fabs(x), sh, sl, h, l;
    if (disnan(x)) return x + x;
    if (a > 1) return (x - x) / (x - x);
    if (a < TINYX) return x;
    if (a == 1) h = PIO2H + PIO2L;
    else {
        cosside(a, &sh, &sl);
        h = atanq(a, 0, sh, sl, &l);
        h = h + l;
    }
    return dneg(x) ? -h : h;
}

double acos(double x)
{
    double a = fabs(x), sh, sl, h, l;
    if (disnan(x)) return x + x;
    if (a > 1) return (x - x) / (x - x);
    if (x == 1) return 0;
    if (x == -1) return PIH + PIL;
    cosside(a, &sh, &sl);
    h = atanq(sh, sl, a, 0, &l);
    if (dneg(x)) h = pi_minus(h, l, &l);
    return h + l;
}

float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
float tanf(float x) { return (float)tan(x); }
float atanf(float x) { return (float)atan(x); }
float atan2f(float y, float x) { return (float)atan2(y, x); }
