/* compat.h - what awk takes from a libc with wide characters and
 * trinix's does not have (TRINIX.md); awk.h and run.c include it under
 * __trinix__, compat.c has the code, under names of its own. A char is
 * a whole code point on trivm, so awk's UTF-8 is one char a character
 * there (MB_CUR_MAX 1); binary machines keep text in UTF-8 (4).
 * trinix's own file. */
#ifndef AWK_COMPAT_H
#define AWK_COMPAT_H
#ifdef __trivm__
#define MB_CUR_MAX 1
#else
#define MB_CUR_MAX 4
#endif
#ifndef FOPEN_MAX
#define FOPEN_MAX 16	/* <stdio.h> has none; awk grows its table by this */
#endif
/* libc has srandom, but <stdlib.h> does not declare it */
void srandom(unsigned seed);
/* case of a code point: ASCII, Latin-1, Greek and Cyrillic */
#define towupper compat_towupper
#define towlower compat_towlower
int towupper(int c);
int towlower(int c);
#endif
