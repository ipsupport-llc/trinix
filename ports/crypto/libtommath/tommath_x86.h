/* tommath_x86.h - trinix on x86-64: the 128-bit steps of the
 * 60-bit digits (tommath.h). trc has no 128-bit type, so what
 * upstream writes as mp_word arithmetic on digit products is,
 * under MP_TRINIX_X86, a call to one of these. They are assembly
 * in libc (os/lib/arch/x86_64/ltmx86.tas) on MUL's rdx:rax and
 * ADC - baseline instructions both, so they run on every x86-64.
 * A product or a column sum travels as a (hi, lo) pair of words;
 * LTM_SHR60 moves the pair down one digit, LTM_LO60 takes the
 * digit out of it. What only needs a product's low 60 bits stays
 * plain C: (a * b) & MP_MASK in a uint64_t is that, wrap and all. */
#ifndef TOMMATH_X86_H_
#define TOMMATH_X86_H_

/* the low digit of a * b + u + *carry, the rest back in *carry */
unsigned long ltm_madd(unsigned long a, unsigned long b, unsigned long u, unsigned long *carry);
/* (*hi:*lo) += the k products a[i] * b[-i]; ltm_sqcol counts each twice */
void ltm_col(const unsigned long *a, const unsigned long *b, long k, unsigned long *hi, unsigned long *lo);
void ltm_sqcol(const unsigned long *a, const unsigned long *b, long k, unsigned long *hi, unsigned long *lo);
/* (hi:lo) / d, for hi < d */
unsigned long ltm_div128(unsigned long hi, unsigned long lo, unsigned long d);
unsigned long ltm_divmod128(unsigned long hi, unsigned long lo, unsigned long d, unsigned long *rem);

/* lo = the low digit of a * b + u + carry, carry = the rest: the
 * shape of every inner loop that upstream writes with mp_word */
#define LTM_STEP(lo, a, b, u, carry) do { \
      unsigned long cy_ = (unsigned long)(carry); \
      (lo) = (mp_digit)ltm_madd((unsigned long)(a), (unsigned long)(b), (unsigned long)(u), &cy_); \
      (carry) = (mp_digit)cy_; \
   } while (0)

#define LTM_LO60(hi, lo) ((mp_digit)(lo) & MP_MASK)
#define LTM_SHR60(hi, lo) do { \
      (lo) = ((lo) >> MP_DIGIT_BIT) | ((hi) << (64 - MP_DIGIT_BIT)); \
      (hi) >>= MP_DIGIT_BIT; \
   } while (0)

#endif
