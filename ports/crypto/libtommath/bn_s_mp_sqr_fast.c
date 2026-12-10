#include "tommath_private.h"
#ifdef MP_TRINIX_X86
#include "tommath_x86.h"
#endif
#ifdef BN_S_MP_SQR_FAST_C
/* LibTomMath, multiple-precision integer library -- Tom St Denis */
/* SPDX-License-Identifier: Unlicense */

/* the jist of squaring...
 * you do like mult except the offset of the tmpx [one that
 * starts closer to zero] can't equal the offset of tmpy.
 * So basically you set up iy like before then you min it with
 * (ty-tx) so that it never happens.  You double all those
 * you add in the inner loop

After that loop you do the squares and add them in.
*/

#ifdef __trivm__
mp_err s_mp_sqr_fast(const mp_int *a, mp_int *b)
{
   mp_word  w, c, x, y;
   mp_digit *px, *py, *pb;
   int      ix, k, tx, ty, pa, olduse, au = a->used;
   mp_err   err;
   mp_digit W[MP_WARRAY];

   pa = au + au;
   if (b->alloc < pa) {
      if ((err = mp_grow(b, pa)) != MP_OKAY) {
         return err;
      }
   }
   c = 0;
   for (ix = 0; ix < pa; ix++) {
      ty = MP_MIN(au - 1, ix);
      tx = ix - ty;
      px = a->dp + tx;
      py = a->dp + ty;
      /* the products below the diagonal, once */
      k = MP_MIN(au - tx, ty + 1);
      k = MP_MIN(k, (ty - tx + 1) / 2);
      w = 0;
      MP_TRIVM_DOT(w, px, py, k, x, y)
      w = w + w + c;
      if ((ix & 1) == 0) {
         x = a->dp[ix / 2];
         w += x * x;
      }
      c = w / 65536;
      W[ix] = w - c * 65536;
   }
   olduse = b->used;
   b->used = pa;
   pb = b->dp;
   for (ix = 0; ix < pa; ix++) {
      pb[ix] = W[ix];
   }
   MP_ZERO_DIGITS(pb + pa, olduse - pa);
   mp_clamp(b);
   return MP_OKAY;
}
#elif defined(MP_TRINIX_X86)
/* trinix on x86-64: as s_mp_mul_digs_fast there, with ltm_sqcol
 * counting the off-diagonal products twice and the diagonal once */
mp_err s_mp_sqr_fast(const mp_int *a, mp_int *b)
{
   unsigned long hi = 0, lo = 0;
   int      ix, k, tx, ty, pa, olduse, au = a->used;
   mp_err   err;
   mp_digit W[MP_WARRAY], *pb;

   pa = au + au;
   if (b->alloc < pa) {
      if ((err = mp_grow(b, pa)) != MP_OKAY) {
         return err;
      }
   }
   for (ix = 0; ix < pa; ix++) {
      ty = MP_MIN(au - 1, ix);
      tx = ix - ty;
      k = MP_MIN(au - tx, ty + 1);
      k = MP_MIN(k, (ty - tx + 1) / 2);
      ltm_sqcol(a->dp + tx, a->dp + ty, k, &hi, &lo);
      if ((ix & 1) == 0) {
         ltm_col(a->dp + ix / 2, a->dp + ix / 2, 1, &hi, &lo);
      }
      W[ix] = LTM_LO60(hi, lo);
      LTM_SHR60(hi, lo);
   }
   olduse = b->used;
   b->used = pa;
   pb = b->dp;
   for (ix = 0; ix < pa; ix++) {
      pb[ix] = W[ix];
   }
   MP_ZERO_DIGITS(pb + pa, olduse - pa);
   mp_clamp(b);
   return MP_OKAY;
}
#else
mp_err s_mp_sqr_fast(const mp_int *a, mp_int *b)
{
   int       olduse, pa, ix, iz;
   mp_digit  W[MP_WARRAY], *tmpx;
   mp_word   W1;
   mp_err    err;

   /* grow the destination as required */
   pa = a->used + a->used;
   if (b->alloc < pa) {
      if ((err = mp_grow(b, pa)) != MP_OKAY) {
         return err;
      }
   }

   /* number of output digits to produce */
   W1 = 0;
   for (ix = 0; ix < pa; ix++) {
      int      tx, ty, iy;
      mp_word  _W;
      mp_digit *tmpy;

      /* clear counter */
      _W = 0;

      /* get offsets into the two bignums */
      ty = MP_MIN(a->used-1, ix);
      tx = ix - ty;

      /* setup temp aliases */
      tmpx = a->dp + tx;
      tmpy = a->dp + ty;

      /* this is the number of times the loop will iterrate, essentially
         while (tx++ < a->used && ty-- >= 0) { ... }
       */
      iy = MP_MIN(a->used-tx, ty+1);

      /* now for squaring tx can never equal ty
       * we halve the distance since they approach at a rate of 2x
       * and we have to round because odd cases need to be executed
       */
      iy = MP_MIN(iy, ((ty-tx)+1)>>1);

      /* execute loop */
      for (iz = 0; iz < iy; iz++) {
         _W += (mp_word)*tmpx++ * (mp_word)*tmpy--;
      }

      /* double the inner product and add carry */
      _W = _W + _W + W1;

      /* even columns have the square term in them */
      if (((unsigned)ix & 1u) == 0u) {
         _W += (mp_word)a->dp[ix>>1] * (mp_word)a->dp[ix>>1];
      }

      /* store it */
      W[ix] = (mp_digit)_W & MP_MASK;

      /* make next carry */
      W1 = _W >> (mp_word)MP_DIGIT_BIT;
   }

   /* setup dest */
   olduse  = b->used;
   b->used = a->used+a->used;

   {
      mp_digit *tmpb;
      tmpb = b->dp;
      for (ix = 0; ix < pa; ix++) {
         *tmpb++ = W[ix] & MP_MASK;
      }

      /* clear unused digits [that existed in the old copy of c] */
      MP_ZERO_DIGITS(tmpb, olduse - ix);
   }
   mp_clamp(b);
   return MP_OKAY;
}
#endif /* __trivm__ */
#endif
