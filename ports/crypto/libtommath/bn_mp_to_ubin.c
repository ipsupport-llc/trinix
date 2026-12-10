#include "tommath_private.h"
#ifdef BN_MP_TO_UBIN_C
/* LibTomMath, multiple-precision integer library -- Tom St Denis */
/* SPDX-License-Identifier: Unlicense */

/* store in unsigned [big endian] format */
mp_err mp_to_ubin(const mp_int *a, unsigned char *buf, size_t maxlen, size_t *written)
{
#ifdef __trinix__
   /* trinix: read the bytes out of the digits in one pass, the
    * inverse of bn_mp_from_ubin.c's packing. Upstream copies the
    * integer and divides it by 2^8 per byte: the same quadratic,
    * 6.4M instructions for 2048 bits. A byte is the 8 bits at its
    * bit position, split over two digits at most. */
   static const long p2[29] = {
      1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192,
      16384, 32768, 65536, 131072, 262144, 524288, 1048576, 2097152,
      4194304, 8388608, 16777216, 33554432, 67108864, 134217728, 268435456
   };
   size_t x, count;

   count = mp_ubin_size(a);
   if (count > maxlen) {
      return MP_BUF;
   }
   for (x = 0; x < count; x++) {
      size_t bitpos = (count - 1u - x) * 8u;
      int d = (int)(bitpos / (size_t)MP_DIGIT_BIT);
      int off = (int)(bitpos % (size_t)MP_DIGIT_BIT);
#if MP_DIGIT_BIT > 28
      /* as bn_mp_from_ubin.c: shifts, not the 2^28 table */
      long b = (long)((a->dp[d] >> off) & 255u);
      if (off + 8 > MP_DIGIT_BIT && d + 1 < a->used) {
         b |= (long)((a->dp[d + 1] << (MP_DIGIT_BIT - off)) & 255u);
      }
#else
      long b = ((long)a->dp[d] / p2[off]) % 256;
      if (off + 8 > MP_DIGIT_BIT && d + 1 < a->used) {
         b += ((long)a->dp[d + 1] % p2[off + 8 - MP_DIGIT_BIT]) * p2[MP_DIGIT_BIT - off];
      }
#endif
      buf[x] = (unsigned char)b;
   }
   if (written != NULL) {
      *written = count;
   }
   return MP_OKAY;
#else
   size_t  x, count;
   mp_err  err;
   mp_int  t;

   count = mp_ubin_size(a);
   if (count > maxlen) {
      return MP_BUF;
   }

   if ((err = mp_init_copy(&t, a)) != MP_OKAY) {
      return err;
   }

   for (x = count; x --> 0u;) {
#ifndef MP_8BIT
      buf[x] = (unsigned char)(t.dp[0] & 255u);
#else
      buf[x] = (unsigned char)(t.dp[0] | ((t.dp[1] & 1u) << 7));
#endif
      if ((err = mp_div_2d(&t, 8, &t, NULL)) != MP_OKAY) {
         goto LBL_ERR;
      }
   }

   if (written != NULL) {
      *written = count;
   }

LBL_ERR:
   mp_clear(&t);
   return err;
#endif
}
#endif
