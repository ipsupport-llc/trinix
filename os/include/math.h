/* math.h - libm: trivm's ternary floating point (os/lib/arch/trivm/
 * math.c; sqrt and sqrtf are single FPU instructions), IEEE binary64
 * and binary32 on riscv64 (os/lib/arch/riscv64/math*.c, fpu.tas). */
#ifndef _MATH_H
#define _MATH_H

#define HUGE_VAL  1e99999
#define HUGE_VALF 1e99999f
#define HUGE_VALL HUGE_VAL
#define INFINITY  1e99999f
#define NAN       (0.0f / 0.0f)

#define M_E        2.71828182845904523536028747135
#define M_LOG2E    1.44269504088896340735992468100
#define M_LOG10E   0.434294481903251827651128918917
#define M_LN2      0.693147180559945309417232121458
#define M_LN10     2.30258509299404568401799145468
#define M_PI       3.14159265358979323846264338328
#define M_PI_2     1.57079632679489661923132169164
#define M_PI_4     0.785398163397448309615660845820
#define M_1_PI     0.318309886183790671537767526745
#define M_2_PI     0.636619772367581343075535053490
#define M_2_SQRTPI 1.12837916709551257389615890312
#define M_SQRT2    1.41421356237309504880168872421
#define M_SQRT1_2  0.707106781186547524400844362105

#define isnan(x)    ((x) != (x))
#define isinf(x)    ((x) == INFINITY || (x) == -INFINITY)
#define isfinite(x) (!isnan(x) && !isinf(x))
#define isunordered(x, y) (isnan(x) || isnan(y))
#define isgreater(x, y)  ((x) > (y))
#define isgreaterequal(x, y) ((x) >= (y))
#define isless(x, y)     ((x) < (y))
#define islessequal(x, y) ((x) <= (y))
#define islessgreater(x, y) ((x) != (y) && !isunordered(x, y))
#define FP_NAN       0
#define FP_INFINITE  1
#define FP_ZERO      2
#define FP_SUBNORMAL 3
#define FP_NORMAL    4
#ifdef __trivm__
#define isnormal(x) (isfinite(x) && (x) != 0)
#define signbit(x)  ((x) < 0)
#define fpclassify(x) (isnan(x) ? FP_NAN : isinf(x) ? FP_INFINITE : (x) == 0 ? FP_ZERO : FP_NORMAL)
#else
/* IEEE: -0.0 and a NaN have a sign bit, small numbers are subnormal
 * (a float argument becomes a double exactly) */
int __signbit(double x);
int __fpclassify(double x);
#define signbit(x)  __signbit(x)
#define fpclassify(x) __fpclassify(x)
#define isnormal(x) (fpclassify(x) == FP_NORMAL)
#endif

double sqrt(double x);
double fabs(double x);
double floor(double x);
double ceil(double x);
double trunc(double x);
double round(double x);
double rint(double x);
double nearbyint(double x);
long lround(double x);
long lrint(double x);
double fmod(double x, double y);
double remainder(double x, double y);
double modf(double x, double *ip);
double frexp(double x, int *e);
double ldexp(double x, int e);
double scalbn(double x, int e);
double copysign(double x, double y);
double fmin(double a, double b);
double fmax(double a, double b);
double fdim(double a, double b);
double fma(double a, double b, double c);
double exp(double x);
double exp2(double x);
double expm1(double x);
double log(double x);
double log2(double x);
double log10(double x);
double log1p(double x);
double pow(double x, double y);
double cbrt(double x);
double hypot(double x, double y);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);

float sqrtf(float x);
float fabsf(float x);
float floorf(float x);
float ceilf(float x);
float truncf(float x);
float roundf(float x);
float fmodf(float x, float y);
float expf(float x);
float logf(float x);
float log10f(float x);
float powf(float x, float y);
float sinf(float x);
float cosf(float x);
float tanf(float x);
float atanf(float x);
float atan2f(float y, float x);
float hypotf(float x, float y);

#define sqrtl sqrt
#define fabsl fabs
#define floorl floor
#define ceill ceil
#define powl pow
#define expl exp
#define logl log
#endif
