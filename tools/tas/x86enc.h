/* x86enc.h - x86-64 encoding helpers, shared by tas (tas/x86_64.c)
 * and tld (tld/x86_64.c), and the relocation kinds of TOB8 on x86-64
 * (docs/PORT-X86-64.md §2).
 *
 * Fields are put in and taken out by multiplication, division and
 * remainder only (the trc subset): no bit operators, no unsigned
 * arithmetic, so a trivm-hosted tas or tld writes the same bytes as
 * the host's.
 */
#ifndef X86ENC_H
#define X86ENC_H

/* TOB8's relocation kinds on x86-64: an 8-byte or 4-byte absolute
 * field, and a 4-byte PC-relative field (S + A - P - 4: a rel32 of a
 * jump or call, a rip-relative displacement) */
enum { X_ABS64 = 1, X_ABS32, X_PC32 };

#define X_P32 4294967296L

/* x mod m in 0..m-1 */
static long x_mod(long x, long m)
{
    x = x % m;
    return x < 0 ? x + m : x;
}

/* floor(x / m) */
static long x_fdiv(long x, long m)
{
    long q = x / m;
    if (q * m > x) q--;
    return q;
}

static int x_fits(long v, long lo, long hi) { return v >= lo && v <= hi; }
#endif
