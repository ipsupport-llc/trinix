/* tyrandom.c - Tryton's random module (os/include/tryton.h,
 * docs/TRYTON-LIB.md): CPython's MT19937 exactly. Every word of the
 * generator is kept as a nonnegative 32-bit value in a long; additions
 * and multiplications are reduced modulo 2^32 explicitly, so the
 * 27-trit word and a 64-bit one compute the same bits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tryton.h>

#define RN 624
#define RM 397
#define M32 4294967296L
#define MATRIX_A 2567483615L      /* 0x9908b0df */
#define UPPER 2147483648L         /* 0x80000000 */
#define TYINTMAX 3812798742493L   /* (3^27 - 1) / 2 */

static long mt[RN];
static int mtx = RN + 1, ready;

static long add32(long a, long b) { return (a + b) % M32; }
static long sub32(long a, long b) { long r = (a - b) % M32; return r < 0 ? r + M32 : r; }

/* a * b mod 2^32. Split both into 16-bit halves: the high*high term
 * is shifted out whole, and no intermediate is wider than 33 bits. */
static long mul32(long a, long b)
{
    long al = a % 65536L, ah = a / 65536L;
    long bl = b % 65536L, bh = b / 65536L;
    long r = al * bl;
    r += (al * bh % 65536L) * 65536L;
    r += (ah * bl % 65536L) * 65536L;
    return r % M32;
}

/* x << n, keeping the low 32 bits only, without an intermediate wider
 * than 32 bits (the machine's bit window is 2^40). */
static long shl32(long x, long n)
{
    if (n == 7) return (x % 33554432L) * 128L;
    return (x % 131072L) * 32768L;      /* n == 15 */
}

static void init_genrand(long seed)
{
    mt[0] = seed;
    for (int i = 1; i < RN; i++) {
        long x = mt[i - 1] ^ (mt[i - 1] / 1073741824L);
        mt[i] = add32(mul32(1812433253L, x), i);
    }
    mtx = RN;
}

static void init_by_array(long *key, long keylen)
{
    init_genrand(19650218L);
    int i = 1, j = 0;
    for (int k = keylen > RN ? keylen : RN; k; k--) {
        long x = mt[i - 1] ^ (mt[i - 1] / 1073741824L);
        mt[i] = add32(mt[i] ^ mul32(1664525L, x), add32(key[j], j));
        i++;
        j++;
        if (i >= RN) { mt[0] = mt[RN - 1]; i = 1; }
        if (j >= keylen) j = 0;
    }
    for (int k = RN - 1; k; k--) {
        long x = mt[i - 1] ^ (mt[i - 1] / 1073741824L);
        mt[i] = sub32(mt[i] ^ mul32(1566083941L, x), i);
        i++;
        if (i >= RN) { mt[0] = mt[RN - 1]; i = 1; }
    }
    mt[0] = UPPER;
}

/* CPython seeds an int from its absolute value, least significant
 * 32-bit word first. A Tryton int is below 2^42, so there are at most
 * two words. */
void ty_rseed(long n)
{
    long key[2];
    long a = n < 0 ? -n : n;
    key[0] = a % M32;
    key[1] = a / M32;
    init_by_array(key, key[1] ? 2 : 1);
    ready = 1;
}

void ty_rseed0(void)
{
    /* _randommodule.c seeds an unseeded generator from 624 words of
     * operating-system entropy, little endian, through init_by_array. */
    TyBytes *b = ty_urandom(RN * 4);
    long key[RN];
    for (long i = 0; i < RN; i++)
        key[i] = b->v[i * 4] + b->v[i * 4 + 1] * 256L + b->v[i * 4 + 2] * 65536L + b->v[i * 4 + 3] * 16777216L;
    init_by_array(key, RN);
    ready = 1;
}

static void twist(void)
{
    for (int i = 0; i < RN; i++) {
        long y = (mt[i] & UPPER) | (mt[(i + 1) % RN] & (UPPER - 1));
        long x = y / 2;
        if (y % 2) x ^= MATRIX_A;
        mt[i] = mt[(i + RM) % RN] ^ x;
    }
    mtx = 0;
}

static long gen32(void)
{
    if (!ready) ty_rseed0();
    if (mtx >= RN) twist();
    long y = mt[mtx++];
    y ^= y / 2048L;                     /* y >> 11 */
    y ^= shl32(y, 7) & 2636928640L;     /* 0x9d2c5680 */
    y ^= shl32(y, 15) & 4022730752L;    /* 0xefc60000 */
    y ^= y / 262144L;                   /* y >> 18 */
    return y;
}

static long pow2(int n) { return 1L << n; }

/* getrandbits(): the first word is the low 32 bits, as CPython's
 * little-endian conversion makes it. Above 41 bits not every result
 * fits a Tryton int; 42 is composed only when it fits, wider is a
 * v1 limit (docs/TRYTON-LIB.md). */
long ty_rbits(long k)
{
    if (k < 0) ty_fail("ValueError", "Cannot convert negative int");
    if (!k) return 0;
    if (k <= 32) return gen32() / pow2((int)(32 - k));
    if (k > 42) ty_fail("OverflowError", "getrandbits() result does not fit a Tryton int");
    long lo = gen32();
    long bits = k - 32;
    long hi = gen32() / pow2((int)(32 - bits));
    if (k == 42 && (hi > 887 || (hi == 887 && lo > 3162750941L)))
        ty_fail("OverflowError", "getrandbits() result does not fit a Tryton int");
    return lo + hi * M32;
}

static int bitlength(long n)
{
    int k = 0;
    while (n) { k++; n /= 2; }
    return k;
}

/* _randbelow(n): k bits with rejection. At k = 42 compare the high
 * and low words before composing, so a rejected result above the
 * 27-trit range is never formed; the draw sequence is unchanged. */
static long randbelow(long n)
{
    int k = bitlength(n);
    if (k <= 41) {
        long r = ty_rbits(k);
        while (r >= n) r = ty_rbits(k);
        return r;
    }
    long nh = n / M32, nl = n % M32;
    for (;;) {
        long lo = gen32();
        long hi = gen32() / 1024L;      /* ten bits */
        if (hi < nh || (hi == nh && lo < nl)) return lo + hi * M32;
    }
}

long ty_rrange1(long stop)
{
    if (stop > 0) return randbelow(stop);
    ty_fail("ValueError", "empty range for randrange()");
    return 0;
}

static char *inum(long v) { return ty_str(v, "i"); }

static void empty_range(long start, long stop, long step, long hasstep)
{
    char *m;
    if (!hasstep) m = ty_scatn(5, "empty range in randrange(", inum(start), ", ", inum(stop), ")");
    else m = ty_scatn(7, "empty range in randrange(", inum(start), ", ", inum(stop), ", ", inum(step), ")");
    ty_fail("ValueError", m);
}

long ty_rrange(long start, long stop, long step, long hasstep)
{
    long width = stop - start, count;
    if (!step) ty_fail("ValueError", "zero step for randrange()");
    if (step == 1) {
        if (width <= 0) empty_range(start, stop, step, hasstep);
        return start + randbelow(width);
    }
    if (step > 0) count = ty_floordiv(width + step - 1, step);
    else count = ty_floordiv(width + step + 1, step);
    if (count <= 0) empty_range(start, stop, step, hasstep);
    return start + step * randbelow(count);
}

long ty_rint(long a, long b)
{
    if (b < a) {
        char *m = ty_scatn(5, "empty range in randint(", inum(a), ", ", inum(b), ")");
        ty_fail("ValueError", m);
    }
    return a + randbelow(b - a + 1);
}

long ty_rchoicel(TyList *xs)
{
    if (!xs->len) ty_fail("IndexError", "Cannot choose from an empty sequence");
    return xs->v[randbelow(xs->len)];
}

char *ty_rchoices(char *s)
{
    long n = ty_slen(s);
    if (!n) ty_fail("IndexError", "Cannot choose from an empty sequence");
    return ty_sindex(s, randbelow(n));
}

void ty_rshuffle(TyList *xs)
{
    for (long i = xs->len - 1; i > 0; i--) {
        long j = randbelow(i + 1);
        long t = xs->v[i];
        xs->v[i] = xs->v[j];
        xs->v[j] = t;
    }
}

static long samplesetsize(long k)
{
    long size = 21;
    if (k > 5) {
        long p = 1, need = k * 3;
        while (p < need) p *= 4;
        size += p;
    }
    return size;
}

/* sampling without replacement, with CPython's two algorithms and its
 * exact boundary, so the number and order of randbelow() calls match */
TyList *ty_rsample(TyList *population, long k)
{
    long n = population->len;
    if (k < 0 || k > n) ty_fail("ValueError", "Sample larger than population or is negative");
    TyList *result = ty_lnew(k);
    result->len = k;
    if (n <= samplesetsize(k)) {
        TyList *pool = ty_lslice(population, 0, 0, 1, 0);
        for (long i = 0; i < k; i++) {
            long j = randbelow(n - i);
            result->v[i] = pool->v[j];
            pool->v[j] = pool->v[n - i - 1];
        }
        return result;
    }
    long cap = 8;
    while (cap < k * 2) cap *= 2;
    long *selected = ty_gcleaf(cap * sizeof(long));
    for (long i = 0; i < cap; i++) selected[i] = -1;
    for (long i = 0; i < k; i++) {
        long j = randbelow(n);
        for (;;) {
            long p = j & (cap - 1);
            while (selected[p] >= 0 && selected[p] != j) p = (p + 1) & (cap - 1);
            if (selected[p] < 0) { selected[p] = j; break; }
            j = randbelow(n);
        }
        result->v[i] = population->v[j];
    }
    return result;
}
