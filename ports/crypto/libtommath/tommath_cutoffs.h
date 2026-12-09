/* LibTomMath, multiple-precision integer library -- Tom St Denis */
/* SPDX-License-Identifier: Unlicense */
/*
   Current values evaluated on an AMD A8-6600K (64-bit).
   Type "make tune" to optimize them for your machine but
   be aware that it may take a long time. It took 2:30 minutes
   on the aforementioned machine for example.
 */

#ifdef __trinix__
/* trinix, measured with cryptotest bench bnOP@BITS#CUTOFF on all
 * three machines (ports/crypto/TRINIX.md): Karatsuba's allocations
 * and adds cost more than the digit products they save below about
 * 200 digits - on trivm a digit product is six instructions - so
 * the comba keeps everything up to 4096-bit operands on the binary
 * machines (147 digits of 28 bits) and 2048-bit on trivm (128 of
 * 16), and Karatsuba wins above that (a 4096-bit exptmod is 1.4x
 * on trivm, an 8192-bit product 1.7x). Upstream's 80/120 made a
 * 2048-bit exptmod 1.4x slower on trivm. */
#define MP_DEFAULT_KARATSUBA_MUL_CUTOFF 200
#define MP_DEFAULT_KARATSUBA_SQR_CUTOFF 200
#else
#define MP_DEFAULT_KARATSUBA_MUL_CUTOFF 80
#define MP_DEFAULT_KARATSUBA_SQR_CUTOFF 120
#endif
#define MP_DEFAULT_TOOM_MUL_CUTOFF      350
#define MP_DEFAULT_TOOM_SQR_CUTOFF      400
