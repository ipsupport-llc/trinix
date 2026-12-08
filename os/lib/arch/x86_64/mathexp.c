/* mathexp.c - riscv64 libm: exponentials, logarithms, pow, cbrt and
 * hypot, within 1 ulp (most results are correctly rounded).
 *
 * exp: x = k ln2 / 32 + r, |r| <= ln2 / 64, with ln2 / 32 in two parts
 * so k times the first is exact; e^x = 2^(k / 32) e^r, 2^(j / 32) from a
 * table of double-doubles, e^r - 1 by its Taylor series.
 * log: x = 2^e m, m in [1, 2); with inv a 7-bit approximation of 1 / m
 * from a table by m's top 6 bits, r = m inv - 1 is exact (one fma) and
 * |r| < 2^-6; log x = e ln2 - log(inv) + log1p(r), the series of
 * log1p to r^13. Near 1 the series is taken on x - 1 directly.
 * pow: e^(y log|x|) with log as a double-double, so the error of the
 * product stays far below an ulp of the result.
 * sinh, cosh, tanh, asinh, acosh and atanh: as formulas in e^x - 1, e^x
 * and log1p over double-doubles, so nothing cancels. */
#include "mathint.h"

/* ln2 = L1 + L2 + L3, L1 with 36 bits */
#define L1 0.69314718055829871
#define L2 1.6465949582897082e-12
#define L3 (-1.0077949135905144e-28)
#define LN2H 0.69314718055994529
#define LN2L 2.3190468138462996e-17
#define INVLN2H 1.4426950408889634
#define INVLN2L 2.0355273740931033e-17
#define INVLN10H 0.43429448190325182
#define INVLN10L 1.0983196502167651e-17
#define K32LN2 46.166241308446828          /* 32 / ln2 */

#define HUGE 1.0e300
#define TINY 1.0e-300

/* 2^(j / 32), j = 0..31, as hi, lo */
static double exp2tab[64] = {
    1.0, 0.0,
    1.0218971486541166, 5.1092250289734439e-17,
    1.0442737824274138, 8.5518897055379649e-17,
    1.0671404006768237, -7.8998539668415821e-17,
    1.0905077326652577, -3.0467820798124711e-17,
    1.1143867425958924, 1.0410278456845571e-16,
    1.1387886347566916, 8.9128126760254078e-17,
    1.1637248587775775, 3.8292048369240935e-17,
    1.189207115002721, 3.9820152314656461e-17,
    1.215247359980469, -7.7126306926814881e-17,
    1.241857812073484, 4.6580275918369368e-17,
    1.2690509571917332, 2.6679321313421861e-18,
    1.2968395546510096, 2.5382502794888315e-17,
    1.3252366431597413, -2.8587312100388614e-17,
    1.3542555469368927, 7.7009483798029895e-17,
    1.383909881963832, -6.7705116587947863e-17,
    1.4142135623730951, -9.6672933134529135e-17,
    1.4451808069770467, -3.0237581349939873e-17,
    1.4768261459394993, -3.4839945568927958e-17,
    1.5091644275934228, -1.016455327754295e-16,
    1.5422108254079407, 7.9498348096976209e-17,
    1.5759808451078865, -1.0136916471278304e-17,
    1.6104903319492543, 2.4707192569797888e-17,
    1.6457554781539649, -1.0125679913674773e-16,
    1.681792830507429, 8.1990100205814965e-17,
    1.7186192981224779, -1.851380418263111e-17,
    1.7562521603732995, 2.9601406954488733e-17,
    1.7947090750031072, 1.8227458427912087e-17,
    1.8340080864093424, 3.2831072242456272e-17,
    1.8741676341103, -6.1227634130041426e-17,
    1.9152065613971474, -1.0619946056195963e-16,
    1.9571441241754002, 8.9607677910366678e-17
};

/* for m's top 6 bits j: inv ~ 1 / m (7 bits), -log(inv) as hi, lo */
static double logtab[192] = {
    1.0, 0.0, 0.0,
    0.9765625, 0.023716526617316044, -1.5774243488668215e-18,
    0.9609375, 0.039845908547199674, -3.1295476803152081e-18,
    0.9453125, 0.056239718322876081, -3.2835149805605613e-18,
    0.9375, 0.064538521137571178, -6.470486661692933e-18,
    0.921875, 0.081345639453952401, 5.0770763559311699e-18,
    0.90625, 0.098440072813252524, -4.4390096336751359e-18,
    0.8984375, 0.1070981355563671, -1.73705104015906e-18,
    0.8828125, 0.1246424452072766, -5.8089126789409707e-18,
    0.8671875, 0.14250006260728304, -9.9263882342257491e-18,
    0.859375, 0.15154989812720093, 5.1669593684615594e-18,
    0.8515625, 0.16068238169047347, -3.6501835530478371e-18,
    0.8359375, 0.179201429457711, -1.0785017454858423e-17,
    0.828125, 0.18859116980755003, -7.4321642191969251e-18,
    0.8125, 0.20763936477824449, 1.2053243216686129e-17,
    0.8046875, 0.21730127568998139, 1.6168452453763015e-18,
    0.796875, 0.22705745063534608, 9.5514157627384884e-18,
    0.7890625, 0.23690974707835771, 1.9682402978398164e-18,
    0.7734375, 0.25691041378502721, 2.502843296152504e-17,
    0.765625, 0.26706278524904525, -7.3289153273201695e-18,
    0.7578125, 0.27731928541623435, -7.4452840558351297e-18,
    0.75, 0.2876820724517809, 2.607160616442564e-17,
    0.7421875, 0.29815337231907635, -1.720695867445866e-17,
    0.734375, 0.30873548164961329, -1.6199186085148102e-17,
    0.7265625, 0.31943077076636123, 1.3542568572648111e-18,
    0.71875, 0.33024168687057687, -1.0828321637483858e-17,
    0.7109375, 0.34117075740276714, -1.9366790062602867e-17,
    0.703125, 0.35222059358935209, 5.7233316949182485e-18,
    0.6953125, 0.36339389418747731, 2.1068447522266051e-17,
    0.6875, 0.3746934494414107, -3.9243112288632396e-18,
    0.6796875, 0.38612214526503347, -2.0000766892692867e-17,
    0.671875, 0.39768296766610944, -1.067457448873493e-17,
    0.6640625, 0.40937900742930072, -1.1994027281528269e-17,
    0.65625, 0.42121346507630353, 2.2407148500765553e-17,
    0.6484375, 0.43318965612301924, 2.4923987486736457e-18,
    0.640625, 0.44531101665536404, 7.8671021015366068e-18,
    0.640625, 0.44531101665536404, 7.8671021015366068e-18,
    0.6328125, 0.45758110924717837, 2.558480528798173e-17,
    0.625, 0.47000362924573558, -2.3229412495470032e-17,
    0.6171875, 0.48258241145259567, -3.1570216243602197e-19,
    0.609375, 0.49532143723002542, 1.0369273765482855e-17,
    0.609375, 0.49532143723002542, 1.0369273765482855e-17,
    0.6015625, 0.50822484206593332, -7.5887688925233244e-18,
    0.59375, 0.52129692363328606, 2.9212921959474365e-17,
    0.59375, 0.52129692363328606, 2.9212921959474365e-17,
    0.5859375, 0.53454215038330677, -4.3577686964977421e-17,
    0.578125, 0.54796517071544737, 4.2703624971069435e-17,
    0.5703125, 0.56157082277122605, -1.5688108356895506e-17,
    0.5703125, 0.56157082277122605, -1.5688108356895506e-17,
    0.5625, 0.5753641449035618, 5.214321232885128e-17,
    0.5625, 0.5753641449035618, 5.214321232885128e-17,
    0.5546875, 0.58935038687830177, -2.3920619442246964e-17,
    0.546875, 0.6035350218702582, -2.6893870159130116e-17,
    0.546875, 0.6035350218702582, -2.6893870159130116e-17,
    0.5390625, 0.61792375932235777, 1.524328452694178e-17,
    0.5390625, 0.61792375932235777, 1.524328452694178e-17,
    0.53125, 0.63252255874351049, -2.1085297878853066e-17,
    0.5234375, 0.64733764452865106, 4.9043083887617651e-17,
    0.5234375, 0.64733764452865106, 4.9043083887617651e-17,
    0.515625, 0.6623755218931916, 2.2147294935562399e-17,
    0.515625, 0.6623755218931916, 2.2147294935562399e-17,
    0.5078125, 0.67764299402398009, -3.8931744894412815e-17,
    0.5078125, 0.67764299402398009, -3.8931744894412815e-17,
    0.5, 0.69314718055994529, 2.3190468138462996e-17
};

/* 1/2, 1/6, ... 1/5040: e^r - 1 - r = r^2 (1/2 + r / 6 + ...) */
static double expc[6] = {
    0.5, 0.16666666666666666, 0.041666666666666664, 0.0083333333333333332,
    0.0013888888888888889, 0.00019841269841269841
};

/* log1p(r) - r + r^2 / 2 = r^3 (1/3 - r / 4 + ... - r^10 / 13) */
static double logc[11] = {
    0.33333333333333331, -0.25, 0.20000000000000001, -0.16666666666666666,
    0.14285714285714285, -0.125, 0.1111111111111111, -0.10000000000000001,
    0.090909090909090912, -0.083333333333333329, 0.076923076923076927
};

/* e^(r + rr) 2^(k / 32) = (result + *lo) 2^*m, result near 1; |r| <= ~ln2 / 64 */
static double expcore(long k, double r, double rr, double *lo, long *m)
{
    long j = k % 32;
    if (j < 0) j += 32;
    *m = (k - j) / 32;
    double th = exp2tab[2 * j], tl = exp2tab[2 * j + 1];
    double ql = rr + r * r * poly(r, expc, 6);       /* e^r - 1 = r + ql */
    double ah, ae, s, se;
    two_prod(th, r, &ah, &ae);
    double l = ae + th * ql + tl + tl * r;
    two_sum(th, ah, &s, &se);
    fast_sum(s, l + se, &s, lo);
    return s;
}

/* e^(xh + xl) as (result + *lo) 2^*m; |xh| < 750 */
static double expk(double xh, double xl, double *lo, long *m)
{
    double t = xh * K32LN2, r, rr;
    long k = (long)(t < 0 ? t - 0.5 : t + 0.5);
    double rh = xh - (double)k * (L1 / 32);         /* exact */
    double rl = -((double)k * (L2 / 32)) - (double)k * (L3 / 32);
    two_sum(rh, rl + xl, &r, &rr);                  /* |rr| <= ulp(r) / 2 */
    return expcore(k, r, rr, lo, m);
}

double exp(double x)
{
    double lo, s;
    long m;
    if (disnan(x)) return x + x;
    if (x > 710) return HUGE * HUGE;
    if (x < -746) return TINY * TINY;
    s = expk(x, 0, &lo, &m);
    return scale2(s + lo, m);
}

double exp2(double x)
{
    double lo, s, r, ph, pe;
    long m, k;
    if (disnan(x)) return x + x;
    if (x >= 1024) return HUGE * HUGE;
    if (x < -1080) return TINY * TINY;
    k = (long)(x * 32 < 0 ? x * 32 - 0.5 : x * 32 + 0.5);
    r = x - (double)k / 32;                           /* exact */
    two_prod(r, LN2H, &ph, &pe);
    pe += r * LN2L;
    s = expcore(k, ph, pe, &lo, &m);
    return scale2(s + lo, m);
}

double expm1(double x)
{
    double lo, s, h, e;
    long m;
    if (disnan(x)) return x + x;
    if (x > 710) return HUGE * HUGE;
    if (x < -40) return -1 + TINY;
    if (x > -0.0108 && x < 0.0108) {                  /* k = 0: the series alone */
        if (x == 0) return x;                         /* keeps -0 */
        return x + x * x * poly(x, expc, 6);
    }
    s = expk(x, 0, &lo, &m);
    if (m > 1000) return scale2(s + lo, m);
    s = scale2(s, m);                                 /* exact: m >= -60 here */
    lo = scale2(lo, m);
    two_sum(s, -1, &h, &e);
    return h + (e + lo);
}

/* log1p(r) as hi + *lo for |r| < 2^-6 (r exact) */
static double log1p_series(double r, double *lo)
{
    double ph, pe, s, se, tail;
    two_prod(r, r, &ph, &pe);
    tail = r * ph * poly(r, logc, 11);
    fast_sum(r, -0.5 * ph, &s, &se);
    *lo = se + (-0.5 * pe + tail);
    fast_sum(s, *lo, &s, lo);
    return s;
}

/* log x as hi + *lo for a finite x > 0 */
static double log_dd(double x, double *lo)
{
    double h1, l1, h2, l2, sh, sl;
    long e = 0, j;
    if (x > 0.984375 && x < 1.015625) return log1p_series(x - 1, lo);
    if (dexpo(x) == 0) { x = x * 18014398509481984.0; e = -54; }   /* 2^54 */
    e += dexpo(x) - 1023;
    j = (long)(dbits(x) >> 46 & 63);
    x = dfrom((dbits(x) & MANT_MASK) | 1023UL << 52);               /* m in [1, 2) */
    sh = log1p_series(fma(x, logtab[3 * j], -1), &sl);
    two_sum((double)e * L1, logtab[3 * j + 1], &h1, &l1);
    two_sum(h1, sh, &h2, &l2);
    l1 = l1 + l2 + sl + logtab[3 * j + 2] + (double)e * L2 + (double)e * L3;
    fast_sum(h2, l1, &h1, lo);
    return h1;
}

/* NaN for x < 0, -inf for 0, x itself for +inf and NaN: else 0 */
static int log_special(double x, double *r)
{
    if (disnan(x)) { *r = x + x; return 1; }
    if (x == 0) { *r = -1 / (x * x); return 1; }
    if (x < 0) { *r = (x - x) / (x - x); return 1; }
    if (disinf(x)) { *r = x; return 1; }
    return 0;
}

double log(double x)
{
    double r, lo;
    if (log_special(x, &r)) return r;
    r = log_dd(x, &lo);
    return r + lo;
}

double log2(double x)
{
    double r, lo, h, l;
    if (log_special(x, &r)) return r;
    r = log_dd(x, &lo);
    dd_mul(r, lo, INVLN2H, INVLN2L, &h, &l);
    return h + l;
}

double log10(double x)
{
    double r, lo, h, l;
    if (log_special(x, &r)) return r;
    r = log_dd(x, &lo);
    dd_mul(r, lo, INVLN10H, INVLN10L, &h, &l);
    return h + l;
}

double log1p(double x)
{
    double r, lo, uh, ul;
    if (disnan(x)) return x + x;
    if (x == -1) return -1 / (x - x);
    if (x < -1) return (x - x) / (x - x);
    if (disinf(x)) return x;
    if (x > -0.015625 && x < 0.015625) {
        if (x == 0) return x;
        r = log1p_series(x, &lo);
        return r + lo;
    }
    two_sum(1, x, &uh, &ul);
    r = log_dd(uh, &lo);
    return r + (lo + ul / uh);
}

/* 0: y is not an integer, 1: an odd one, 2: an even one */
static int yint(double y)
{
    long e = dexpo(y) - 1023;
    if (e < 0) return 0;
    if (e > 52) return 2;
    unsigned long b = dbits(y);
    if (e < 52 && (b << (12 + e))) return 0;          /* fraction bits */
    return (b >> (52 - e) & 1) ? 1 : 2;
}

double pow(double x, double y)
{
    double lh, ll, th, te, s, lo;
    long m;
    int yi, neg = 0;
    if (y == 0 || x == 1) return 1;
    if (disnan(x) || disnan(y)) return x + y;
    if (disinf(y)) {
        if (x == -1) return 1;
        return (fabs(x) < 1) == (y > 0) ? 0 : y * y;
    }
    yi = yint(y);
    if (x == 0) {
        if (y < 0) return yi == 1 ? 1 / x : 1 / fabs(x);
        return yi == 1 ? x : 0;
    }
    if (disinf(x)) {
        if (x > 0) return y < 0 ? 0 : x;
        if (y < 0) return yi == 1 ? -0.0 : 0;
        return yi == 1 ? x : -x;
    }
    if (x < 0) {
        if (!yi) return (x - x) / (x - x);
        neg = yi == 1;
        x = -x;
    }
    lh = log_dd(x, &ll);
    two_prod(y, lh, &th, &te);
    te += y * ll;
    if (th > 710) s = HUGE * HUGE;
    else if (th < -746) s = TINY * TINY;
    else {
        s = expk(th, te, &lo, &m);
        s = scale2(s + lo, m);
    }
    return neg ? -s : s;
}

/* ---- hyperbolic functions, from the same exp and log kernels ---- */

/* e^a - 1 as hi + *lo, 0 <= a <= 40 */
static double expm1_dd(double a, double *lo)
{
    double s, l, h, e;
    long m;
    if (a < 0.0108) {
        fast_sum(a, a * a * poly(a, expc, 6), &h, lo);
        return h;
    }
    s = expk(a, 0, &l, &m);
    two_sum(scale2(s, m), -1, &h, &e);
    fast_sum(h, e + scale2(l, m), &h, lo);
    return h;
}

/* log(1 + (uh + ul)) for u >= 0 */
static double log1p_dd(double uh, double ul)
{
    double wh, wl, h, lo;
    two_sum(1, uh, &wh, &wl);
    wl += ul;
    h = log_dd(wh, &lo);
    return h + (lo + wl / wh);
}

#define TINYX 7.450580596923828125e-9          /* 2^-27 */

double sinh(double x)
{
    double a = fabs(x), eh, el, dh, dl, fh, fl, h, l, s, lo;
    long m;
    if (disnan(x)) return x + x;
    if (disinf(x) || a < TINYX) return x;
    if (a > 711) h = HUGE * HUGE;
    else if (a >= 22) {                       /* e^-a is below an ulp */
        s = expk(a, 0, &lo, &m);
        h = scale2(s + lo, m - 1);
    } else {                                  /* (E + E / (E + 1)) / 2 */
        eh = expm1_dd(a, &el);
        two_sum(eh, 1, &dh, &dl);
        dl += el;
        dd_div(eh, el, dh, dl, &fh, &fl);
        dd_add(eh, el, fh, fl, &h, &l);
        h = 0.5 * (h + l);
    }
    return dneg(x) ? -h : h;
}

double cosh(double x)
{
    double a = fabs(x), s, lo, ph, pl, qh, ql, h, l;
    long m;
    if (disnan(x)) return x * x;
    if (disinf(x)) return a;
    if (a < TINYX) return 1;
    if (a > 711) return HUGE * HUGE;
    s = expk(a, 0, &lo, &m);
    if (a >= 22) return scale2(s + lo, m - 1);
    ph = scale2(s, m);                        /* e^a, exactly scaled */
    pl = scale2(lo, m);
    dd_div(1, 0, ph, pl, &qh, &ql);
    dd_add(ph, pl, qh, ql, &h, &l);
    return 0.5 * (h + l);
}

double tanh(double x)
{
    double a = fabs(x), eh, el, dh, dl, h, l;
    if (disnan(x)) return x + x;
    if (a < TINYX) return x;
    if (a > 20) h = 1 - TINY;
    else {                                    /* E / (E + 2), E = e^2a - 1 */
        eh = expm1_dd(2 * a, &el);
        two_sum(eh, 2, &dh, &dl);
        dl += el;
        dd_div(eh, el, dh, dl, &h, &l);
        h = h + l;
    }
    return dneg(x) ? -h : h;
}

/* log(a + sqrt(a^2 + 1)) = log1p(a + a^2 / (1 + sqrt(a^2 + 1))) */
double asinh(double x)
{
    double a = fabs(x), h, lo, ph, pe, qh, ql, sh, sl, uh, ul;
    if (disnan(x)) return x + x;
    if (disinf(x) || a < TINYX) return x;
    if (a > 268435456.0) {                    /* 2^28: log 2a */
        h = log_dd(a, &lo);
        dd_add(h, lo, LN2H, LN2L, &h, &lo);
        h = h + lo;
    } else {
        two_prod(a, a, &ph, &pe);
        two_sum(ph, 1, &qh, &ql);
        ql += pe;
        dd_sqrt(qh, ql, &sh, &sl);
        two_sum(sh, 1, &qh, &ql);
        ql += sl;
        dd_div(ph, pe, qh, ql, &uh, &ul);
        dd_add(uh, ul, a, 0, &uh, &ul);
        h = log1p_dd(uh, ul);
    }
    return dneg(x) ? -h : h;
}

/* log1p(t + sqrt(2t + t^2)), t = x - 1 */
double acosh(double x)
{
    double t, h, lo, ph, pe, qh, ql, sh, sl;
    if (disnan(x)) return x + x;
    if (x < 1) return (x - x) / (x - x);
    if (x == 1) return 0;
    if (disinf(x)) return x;
    if (x > 268435456.0) {
        h = log_dd(x, &lo);
        dd_add(h, lo, LN2H, LN2L, &h, &lo);
        return h + lo;
    }
    t = x - 1;                                /* exact */
    two_prod(t, t, &ph, &pe);
    two_sum(ph, 2 * t, &qh, &ql);
    ql += pe;
    dd_sqrt(qh, ql, &sh, &sl);
    dd_add(sh, sl, t, 0, &sh, &sl);
    return log1p_dd(sh, sl);
}

/* log1p(2a / (1 - a)) / 2 */
double atanh(double x)
{
    double a = fabs(x), dh, dl, uh, ul, h;
    if (disnan(x)) return x + x;
    if (a > 1) return (x - x) / (x - x);
    if (a == 1) return x / (x - x);
    if (a < TINYX) return x;
    two_sum(1, -a, &dh, &dl);
    dd_div(2 * a, 0, dh, dl, &uh, &ul);
    h = 0.5 * log1p_dd(uh, ul);
    return dneg(x) ? -h : h;
}

float expf(float x) { return (float)exp(x); }
float logf(float x) { return (float)log(x); }
float log10f(float x) { return (float)log10(x); }
float powf(float x, float y) { return (float)pow(x, y); }
float hypotf(float x, float y) { return (float)hypot(x, y); }
