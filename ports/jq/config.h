/* config.h - what jq's configure would find on trinix, written by hand
 * (ports/jq/TRINIX.md); the build does not run configure. jq's sources
 * do not include this file: Makefile.trinix turns each #define below
 * into a -D option, as configure's DEFS would. One "#define NAME 1" a
 * line, nothing else on it. What trinix's libc lacks is listed at the
 * end, not defined: jq then uses its own code or leaves the builtin out. */

/* decNumber: number literals keep their digits (vendor/decNumber) */
#define USE_DECNUM 1

/* threads: jv_alloc.c and jv_dtoa_tsd.c keep per-thread state in keys */
#define HAVE_PTHREAD 1
#define HAVE_PTHREAD_KEY_CREATE 1
#define HAVE_PTHREAD_ONCE 1
#define HAVE_ATEXIT 1

/* <unistd.h>, <stdlib.h>, <locale.h> */
#define HAVE_ISATTY 1
#define HAVE_SETENV 1
#define HAVE_SETLOCALE 1

/* <time.h>, <sys/time.h> */
#define HAVE_STRPTIME 1
#define HAVE_STRFTIME 1
#define HAVE_TIMEGM 1
#define HAVE_GMTIME_R 1
#define HAVE_GMTIME 1
#define HAVE_LOCALTIME_R 1
#define HAVE_LOCALTIME 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_TM_TM_GMT_OFF 1

/* <math.h>: each one is a jq builtin of the same name (src/libm.h) */
#define HAVE_ACOS 1
#define HAVE_ACOSH 1
#define HAVE_ASIN 1
#define HAVE_ASINH 1
#define HAVE_ATAN 1
#define HAVE_ATAN2 1
#define HAVE_ATANH 1
#define HAVE_CBRT 1
#define HAVE_CEIL 1
#define HAVE_COPYSIGN 1
#define HAVE_COS 1
#define HAVE_COSH 1
#define HAVE_EXP 1
#define HAVE_EXP2 1
#define HAVE_EXPM1 1
#define HAVE_FABS 1
#define HAVE_FDIM 1
#define HAVE_FLOOR 1
#define HAVE_FMA 1
#define HAVE_FMAX 1
#define HAVE_FMIN 1
#define HAVE_FMOD 1
#define HAVE_FREXP 1
#define HAVE_HYPOT 1
#define HAVE_LDEXP 1
#define HAVE_LOG 1
#define HAVE_LOG10 1
#define HAVE_LOG1P 1
#define HAVE_LOG2 1
#define HAVE_MODF 1
#define HAVE_NEARBYINT 1
#define HAVE_POW 1
#define HAVE_REMAINDER 1
#define HAVE_RINT 1
#define HAVE_ROUND 1
#define HAVE_SCALBN 1
#define HAVE_SIN 1
#define HAVE_SINH 1
#define HAVE_SQRT 1
#define HAVE_TAN 1
#define HAVE_TANH 1
#define HAVE_TRUNC 1

/* not in trinix (configure would leave them undefined):
 *   memmem              jq's own _jq_memmem (src/util.c)
 *   arc4random, getentropy  the hash seed from /dev/urandom (src/jv.c)
 *   alloca, <alloca.h>  used only on Windows
 *   __thread            per-thread state through pthread keys
 *   oniguruma           test, match, capture, scan, splits, split/2,
 *                       sub and gsub fail with jq's "jq was compiled
 *                       without ONIGURUMA regex library" (HAVE_LIBONIG)
 *   drem, erf, erfc, exp10, __exp10, gamma, lgamma, lgamma_r, tgamma,
 *   j0, j1, jn, y0, y1, yn, logb, ilogb, nextafter, nexttoward, scalb,
 *   scalbln, significand
 *                       those builtins are left out ("NAME/0 not
 *                       found at build time") */
