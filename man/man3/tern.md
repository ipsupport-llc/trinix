# TERN(3)

## NAME

tern, t_sum, t_dot, t_mul, t_min, t_max, t_shl, t_ext, t_ins - the machine's ternary operations

## SYNOPSIS

    #include <tern.h>

    long t_sum(long x);
    long t_dot(long a, long b);
    long t_mul(long a, long b);
    long t_min(long a, long b);
    long t_max(long a, long b);
    long t_shl(long x, long n);
    long t_ext(long x, int pos, int len);
    long t_ins(long x, long v, int pos, int len);

## DESCRIPTION

A word is 27 balanced trits, each -1, 0 or +1; trit i of x is its i-th
balanced-ternary digit (x = the sum of trit i times 3^i). These
functions are the trivm instructions that work on trits, under names
that compile on any machine:

- **t_sum**(x): the sum of x's 27 trits (TSUM).
- **t_dot**(a, b): the sum of a_i times b_i over the 27 pairs of trits
  (TDOT): 27 ternary multiply-adds, the step of a ternary neural
  network (tnn(3)).
- **t_mul**(a, b): the product of each pair of trits, a word (TMUL; the
  ternary xnor: a trit times +1 is itself, times -1 its negation).
- **t_min**(a, b), **t_max**(a, b): the minimum and the maximum of each
  pair (TMIN and TMAX, the ternary and and or).
- **t_shl**(x, n): x shifted left by n trits; a negative n shifts right,
  and since the dropped trits are balanced the result is rounded to the
  nearest, not truncated.
- **t_ext**(x, pos, len): the field of len trits from trit pos, as a
  number (TEXT).
- **t_ins**(x, v, pos, len): x with that field replaced by the low len
  trits of v (TINS).

pos and len must be constants, with 0 <= pos, 1 <= len and pos + len
<= 27.

On trivm each is one instruction: the header maps them to trc's
builtins (`__tsum`, `__tdot`, `__tmul`, `__tmin`, `__tmax`, `__tshl`,
`__text`, `__tins`). Elsewhere they are plain C in the header: exact,
the same integers trivm gives for every word, and slow (a loop over the
trits). That C needs a long of at least 43 bits (3^27 < 2^43), so a
64-bit machine.

## EXAMPLES

The dot product of two vectors of trits, 27 at a time:

    long s = 0;
    for (long i = 0; i < words; i++)
        s += t_dot(w[i], x[i]);

## STANDARDS

trinix's own. Code that is not only for trivm calls these, not the
builtins: a bare builtin outside `#ifdef __trivm__` fails the
architecture check of the build. The instructions are in
/usr/share/doc/reference/ISA.md, the builtins in TOOLCHAIN.md there.

## SEE ALSO

tnn(3), trc(1), cc(1), ternary(7)
