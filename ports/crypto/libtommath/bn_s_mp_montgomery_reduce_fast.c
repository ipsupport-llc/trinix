#include "tommath_private.h"
#ifdef MP_TRINIX_X86
#include "tommath_x86.h"
#endif
#ifdef BN_S_MP_MONTGOMERY_REDUCE_FAST_C
/* LibTomMath, multiple-precision integer library -- Tom St Denis */
/* SPDX-License-Identifier: Unlicense */

/* computes xR**-1 == x (mod N) via Montgomery Reduction
 *
 * This is an optimized implementation of montgomery_reduce
 * which uses the comba method to quickly calculate the columns of the
 * reduction.
 *
 * Based on Algorithm 14.32 on pp.601 of HAC.
*/
#ifdef __trivm__
/* Product scanning (the comba form of Montgomery's reduction): column i
 * of x + m*n is summed in one register, m[i] is chosen to clear its low
 * digit, and only the carry goes on; the upper columns are the result.
 * A column holds at most n->used products of two digits plus a carry,
 * so n->used < MP_MAXFAST keeps it below 2^41, as upstream. */
mp_err s_mp_montgomery_reduce_fast(mp_int *x, const mp_int *n, mp_digit rho)
{
   mp_word  w, q, u, v;
   mp_digit *pm, *pn, *xd = NULL;
   int      i, k, nu = n->used, xu = x->used, olduse = x->used;
   mp_err   err;
   mp_digit M[MP_WARRAY];

   if (xu > MP_WARRAY) {
      return MP_VAL;
   }
   if (x->alloc < (nu + 1)) {
      if ((err = mp_grow(x, nu + 1)) != MP_OKAY) {
         return err;
      }
   }
   xd = x->dp;
   w = 0;
   for (i = 0; i < nu; i++) {
      if (i < xu) w += xd[i];
      pm = M;
      pn = n->dp + i;
      k = i;
      MP_TRIVM_DOT(w, pm, pn, k, u, v)
      q = ((w % 65536) * rho) % 65536;
      M[i] = q;
      v = n->dp[0];
      w += q * v;                    /* now w = 0 mod 2^16 */
      w = w / 65536;
   }
   /* the upper columns are the result, x / 2^(16 nu): digit i - nu goes
    * where digit i - nu of x was, which column i no longer reads */
   for (i = nu; i < 2 * nu || i < xu; i++) {
      if (i < xu) w += xd[i];
      if (i < 2 * nu - 1) {
         pm = M + (i - nu + 1);
         pn = n->dp + (nu - 1);
         k = 2 * nu - 1 - i;
         MP_TRIVM_DOT(w, pm, pn, k, u, v)
      }
      q = w / 65536;
      xd[i - nu] = w - q * 65536;
      w = q;
   }
   while (w > 0) {
      q = w / 65536;
      xd[i - nu] = w - q * 65536;
      w = q;
      i++;
   }
   k = i - nu;
   MP_ZERO_DIGITS(xd + k, olduse - k);
   x->used = k;
   mp_clamp(x);
   if (mp_cmp_mag(x, n) != MP_LT) {
      return s_mp_sub(x, n, x);
   }
   return MP_OKAY;
}
#elif defined(MP_TRINIX_X86)
/* trinix on x86-64: the trivm branch's product scanning with the
 * column in a (hi, lo) pair (ltm_col, tommath_x86.h) */
mp_err s_mp_montgomery_reduce_fast(mp_int *x, const mp_int *n, mp_digit rho)
{
   unsigned long hi = 0, lo = 0, d;
   mp_digit q, *xd = NULL;
   int      i, k, nu = n->used, xu = x->used, olduse = x->used;
   mp_err   err;
   mp_digit M[MP_WARRAY];

   if (xu > MP_WARRAY) {
      return MP_VAL;
   }
   if (x->alloc < (nu + 1)) {
      if ((err = mp_grow(x, nu + 1)) != MP_OKAY) {
         return err;
      }
   }
   xd = x->dp;
   for (i = 0; i < nu; i++) {
      if (i < xu) { d = xd[i]; lo += d; hi += (lo < d); }
      ltm_col(M, n->dp + i, i, &hi, &lo);
      q = (mp_digit)((lo & MP_MASK) * rho) & MP_MASK;
      M[i] = q;
      ltm_col(&q, n->dp, 1, &hi, &lo);   /* now the low digit is 0 */
      LTM_SHR60(hi, lo);
   }
   for (i = nu; i < 2 * nu || i < xu; i++) {
      if (i < xu) { d = xd[i]; lo += d; hi += (lo < d); }
      if (i < 2 * nu - 1) {
         ltm_col(M + (i - nu + 1), n->dp + (nu - 1), 2 * nu - 1 - i, &hi, &lo);
      }
      xd[i - nu] = LTM_LO60(hi, lo);
      LTM_SHR60(hi, lo);
   }
   while (hi != 0 || lo != 0) {
      xd[i - nu] = LTM_LO60(hi, lo);
      LTM_SHR60(hi, lo);
      i++;
   }
   k = i - nu;
   MP_ZERO_DIGITS(xd + k, olduse - k);
   x->used = k;
   mp_clamp(x);
   if (mp_cmp_mag(x, n) != MP_LT) {
      return s_mp_sub(x, n, x);
   }
   return MP_OKAY;
}
#else
mp_err s_mp_montgomery_reduce_fast(mp_int *x, const mp_int *n, mp_digit rho)
{
   int     ix, olduse;
   mp_err  err;
   mp_word W[MP_WARRAY];

   if (x->used > MP_WARRAY) {
      return MP_VAL;
   }

   /* get old used count */
   olduse = x->used;

   /* grow a as required */
   if (x->alloc < (n->used + 1)) {
      if ((err = mp_grow(x, n->used + 1)) != MP_OKAY) {
         return err;
      }
   }

   /* first we have to get the digits of the input into
    * an array of double precision words W[...]
    */
   {
      mp_word *_W;
      mp_digit *tmpx;

      /* alias for the W[] array */
      _W   = W;

      /* alias for the digits of  x*/
      tmpx = x->dp;

      /* copy the digits of a into W[0..a->used-1] */
      for (ix = 0; ix < x->used; ix++) {
         *_W++ = *tmpx++;
      }

      /* zero the high words of W[a->used..m->used*2] */
      if (ix < ((n->used * 2) + 1)) {
         MP_ZERO_BUFFER(_W, sizeof(mp_word) * (size_t)(((n->used * 2) + 1) - ix));
      }
   }

   /* now we proceed to zero successive digits
    * from the least significant upwards
    */
   for (ix = 0; ix < n->used; ix++) {
      /* mu = ai * m' mod b
       *
       * We avoid a double precision multiplication (which isn't required)
       * by casting the value down to a mp_digit.  Note this requires
       * that W[ix-1] have  the carry cleared (see after the inner loop)
       */
      mp_digit mu;
      mu = ((W[ix] & MP_MASK) * rho) & MP_MASK;

      /* a = a + mu * m * b**i
       *
       * This is computed in place and on the fly.  The multiplication
       * by b**i is handled by offseting which columns the results
       * are added to.
       *
       * Note the comba method normally doesn't handle carries in the
       * inner loop In this case we fix the carry from the previous
       * column since the Montgomery reduction requires digits of the
       * result (so far) [see above] to work.  This is
       * handled by fixing up one carry after the inner loop.  The
       * carry fixups are done in order so after these loops the
       * first m->used words of W[] have the carries fixed
       */
      {
         int iy;
         mp_digit *tmpn;
         mp_word *_W;

         /* alias for the digits of the modulus */
         tmpn = n->dp;

         /* Alias for the columns set by an offset of ix */
         _W = W + ix;

         /* inner loop */
         for (iy = 0; iy < n->used; iy++) {
            *_W++ += (mp_word)mu * (mp_word)*tmpn++;
         }
      }

      /* now fix carry for next digit, W[ix+1] */
      W[ix + 1] += W[ix] >> (mp_word)MP_DIGIT_BIT;
   }

   /* now we have to propagate the carries and
    * shift the words downward [all those least
    * significant digits we zeroed].
    */
   {
      mp_digit *tmpx;
      mp_word *_W, *_W1;

      /* nox fix rest of carries */

      /* alias for current word */
      _W1 = W + ix;

      /* alias for next word, where the carry goes */
      _W = W + ++ix;

      for (; ix < ((n->used * 2) + 1); ix++) {
         *_W++ += *_W1++ >> (mp_word)MP_DIGIT_BIT;
      }

      /* copy out, A = A/b**n
       *
       * The result is A/b**n but instead of converting from an
       * array of mp_word to mp_digit than calling mp_rshd
       * we just copy them in the right order
       */

      /* alias for destination word */
      tmpx = x->dp;

      /* alias for shifted double precision result */
      _W = W + n->used;

      for (ix = 0; ix < (n->used + 1); ix++) {
         *tmpx++ = *_W++ & (mp_word)MP_MASK;
      }

      /* zero oldused digits, if the input a was larger than
       * m->used+1 we'll have to clear the digits
       */
      MP_ZERO_DIGITS(tmpx, olduse - ix);
   }

   /* set the max used and clamp */
   x->used = n->used + 1;
   mp_clamp(x);

   /* if A >= m then A = A - m */
   if (mp_cmp_mag(x, n) != MP_LT) {
      return s_mp_sub(x, n, x);
   }
   return MP_OKAY;
}
#endif /* __trivm__ */
#endif
