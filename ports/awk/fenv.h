/* fenv.h - trinix's libc has no floating-point exception flags; math.c
 * then sees a range or domain error only through errno, as libm sets it
 * (TRINIX.md). trinix's own file. */
#ifndef _FENV_H
#define _FENV_H
#define FE_ALL_EXCEPT 0
#define feclearexcept(e) 0
#define fetestexcept(e) 0
#endif
