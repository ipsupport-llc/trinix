#include "tommath_private.h"
#ifdef BN_MP_FROM_UBIN_C
/* LibTomMath, multiple-precision integer library -- Tom St Denis */
/* SPDX-License-Identifier: Unlicense */

/* reads a unsigned char array, assumes the msb is stored first [big endian] */
mp_err mp_from_ubin(mp_int *a, const unsigned char *buf, size_t size)
{
#ifdef __trinix__
   /* trinix: pack the bytes into digits in one pass. Upstream's
    * shift-by-8-per-byte is quadratic, and each of its shifts is a
    * helper loop on trivm: reading a 2048-bit integer cost 6.5M
    * instructions (cryptotest bench bnfromubin@2048), as much as
    * the exponentiation it feeds. A byte's bits never overlap
    * another's, so each digit is a sum of byte parts, below the
    * digit radix by construction; the part above a digit goes to
    * the next (MP_DIGIT_BIT is 16, 28 or 60 in the builds here;
    * above 28 the shifts below do the table's work). */
   static const long p2[29] = {
      1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192,
      16384, 32768, 65536, 131072, 262144, 524288, 1048576, 2097152,
      4194304, 8388608, 16777216, 33554432, 67108864, 134217728, 268435456
   };
   mp_err err;
   size_t i;
   int nd = (int)((size * 8u + (size_t)MP_DIGIT_BIT - 1u) / (size_t)MP_DIGIT_BIT);

   if (nd < 1) {
      nd = 1;
   }
   if (a->alloc < nd) {
      if ((err = mp_grow(a, nd)) != MP_OKAY) {
         return err;
      }
   }
   mp_zero(a);
   MP_ZERO_DIGITS(a->dp, nd);
   for (i = 0; i < size; i++) {
      size_t bitpos = (size - 1u - i) * 8u;
      int d = (int)(bitpos / (size_t)MP_DIGIT_BIT);
      int off = (int)(bitpos % (size_t)MP_DIGIT_BIT);
      long b = (long)buf[i];
#if MP_DIGIT_BIT > 28
      /* x86-64's 60-bit digits: the table above ends at 2^28 (its
       * literals must stay words on trivm), and a shift is one
       * instruction here */
      a->dp[d] |= ((mp_digit)b << off) & MP_MASK;
      if (off + 8 > MP_DIGIT_BIT) {
         a->dp[d + 1] |= (mp_digit)b >> (MP_DIGIT_BIT - off);
      }
#else
      if (off + 8 <= MP_DIGIT_BIT) {
         a->dp[d] += (mp_digit)(b * p2[off]);
      } else {
         a->dp[d] += (mp_digit)((b % p2[MP_DIGIT_BIT - off]) * p2[off]);
         a->dp[d + 1] += (mp_digit)(b / p2[MP_DIGIT_BIT - off]);
      }
#endif
   }
   a->used = nd;
   mp_clamp(a);
   return MP_OKAY;
#else
   mp_err err;

   /* make sure there are at least two digits */
   if (a->alloc < 2) {
      if ((err = mp_grow(a, 2)) != MP_OKAY) {
         return err;
      }
   }

   /* zero the int */
   mp_zero(a);

   /* read the bytes in */
   while (size-- > 0u) {
      if ((err = mp_mul_2d(a, 8, a)) != MP_OKAY) {
         return err;
      }

#ifndef MP_8BIT
      a->dp[0] |= *buf++;
      a->used += 1;
#else
      a->dp[0] = (*buf & MP_MASK);
      a->dp[1] |= ((*buf++ >> 7) & 1u);
      a->used += 2;
#endif
   }
   mp_clamp(a);
   return MP_OKAY;
#endif
}
#endif
