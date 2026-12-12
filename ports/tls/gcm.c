/* gcm.c - GHASH for AES-GCM (NIST SP 800-38D), with Shoup's 4-bit
 * tables: the state is multiplied by H one nibble at a time, each
 * step a shift of the whole 128 bits by four and the XOR of a
 * precomputed multiple of H. The table is indexed by nibbles of
 * the state, as in Shoup's method; the key-dependent entries are
 * only ever XORed in full.
 *
 * Two forms of the same 128 bits. On the binary machines four
 * 32-bit words in longs, the first the most significant, shifted
 * and XORed with the native operators. On trivm those operators
 * are helper calls and the shifts divisions (2018M instructions a
 * megabyte, tlsget -g, against AES-CTR's 157M), so there the bits
 * are kept as trits like the crypto port keeps them: eight 16-bit
 * chunks, bit 0 the trit +1 and bit 1 the trit -1 (tomcrypt_trivm.h);
 * XOR is TMUL, a shift by four bits a trit shift and a field
 * insert, one instruction each. ghash_zero makes the zero state
 * of whichever form. */
#include "tlsint.h"
#ifdef __trivm__
#include "tomcrypt_trivm.h"
#endif
#if defined(__x86_64__) && defined(__trinix__)
#include <cpuid.h>
/* one GHASH multiply on PCLMULQDQ, in libc (os/lib/arch/x86_64/
 * ghashx.tas); hr is H with each byte's bits reversed (ghash_init) */
void ghashx_mult(unsigned char y[16], const unsigned char *hr);
#define GHASH_X86() ((cpuid_features() & (CPUID_PCLMUL | CPUID_SSSE3)) == (CPUID_PCLMUL | CPUID_SSSE3))
#endif

/* the reduction of the four bits shifted out, for the top 16 bits */
static const long last4[16] = {
    0x0000, 0x1c20, 0x3840, 0x2460, 0x7080, 0x6ca0, 0x48c0, 0x54e0,
    0xe100, 0xfd20, 0xd940, 0xc560, 0x9180, 0x8da0, 0xa9c0, 0xb5e0
};

/* h[n] = H times the polynomial of the four bits of n (bit 8 first),
 * as four 32-bit words; both forms below start from this table */
static void hwords(long hw[16][4], const unsigned char *h)
{
    long v[4];
    int i, j, k;
    for (i = 0; i < 4; i++)
        v[i] = (((long)h[4 * i] * 256 + h[4 * i + 1]) * 256 + h[4 * i + 2]) * 256 + h[4 * i + 3];
    for (k = 0; k < 4; k++) { hw[0][k] = 0; hw[8][k] = v[k]; }
    for (i = 4; i > 0; i /= 2) {
        long t = v[3] % 2 ? 0xe1000000L : 0;
        v[3] = v[3] / 2 + v[2] % 2 * 2147483648L;
        v[2] = v[2] / 2 + v[1] % 2 * 2147483648L;
        v[1] = v[1] / 2 + v[0] % 2 * 2147483648L;
        v[0] = v[0] / 2 ^ t;
        for (k = 0; k < 4; k++) hw[i][k] = v[k];
    }
    for (i = 2; i <= 8; i *= 2)
        for (j = 1; j < i; j++)
            for (k = 0; k < 4; k++) hw[i + j][k] = hw[i][k] ^ hw[j][k];
}

#ifdef __trivm__

/* a 4-trit field's balanced value (+40) to its nibble, and to the
 * trit form of the nibble's reduction (last4 as a 16-bit chunk) */
static signed char nibtab[81];
static long redtab[81];
static int tabready;

static void mktabs(void)
{
    int n;
    LTC_TRIVM_INIT();
    for (n = 0; n < 16; n++) {
        long e = __text(ltc_trivm_t16[n], 0, 4) + 40;
        nibtab[e] = (signed char)n;
        redtab[e] = ltc_trivm_t16[last4[n]];
    }
    tabready = 1;
}

void ghash_zero(long *y)
{
    int i;
    for (i = 0; i < 8; i++) y[i] = LTC_TRIVM_ONES;   /* 16 zero bits */
}

void ghash_init(struct ghash *g, const unsigned char *h)
{
    long hw[16][4];
    int i, k;
    if (!tabready) mktabs();
    hwords(hw, h);
    for (i = 0; i < 16; i++)
        for (k = 0; k < 4; k++) {
            g->h[i][2 * k] = ltc_trivm_t16[hw[i][k] / 65536];
            g->h[i][2 * k + 1] = ltc_trivm_t16[hw[i][k] % 65536];
        }
}

/* one step on the scalar chunks z0..z7 (register locals, no indexed
 * addressing): shift the 128 bits by four and XOR row t. Chunks are
 * done from z7 down, each taking the old low trits of its neighbour. */
#define GCM_STEP(t) do { \
    long rem_ = __text(z7, 0, 4) + 40; \
    z7 = __tmul(__tins(__tshl(z7, -4), z6, 12, 4), (t)[7]); \
    z6 = __tmul(__tins(__tshl(z6, -4), z5, 12, 4), (t)[6]); \
    z5 = __tmul(__tins(__tshl(z5, -4), z4, 12, 4), (t)[5]); \
    z4 = __tmul(__tins(__tshl(z4, -4), z3, 12, 4), (t)[4]); \
    z3 = __tmul(__tins(__tshl(z3, -4), z2, 12, 4), (t)[3]); \
    z2 = __tmul(__tins(__tshl(z2, -4), z1, 12, 4), (t)[2]); \
    z1 = __tmul(__tins(__tshl(z1, -4), z0, 12, 4), (t)[1]); \
    z0 = __tmul(__tmul(__tins(__tshl(z0, -4), LTC_TRIVM_ONES, 12, 4), redtab[rem_]), (t)[0]); \
} while (0)

/* y = y * H: the nibbles of y, from its last byte's low nibble up */
static void mult(struct ghash *g, long *y)
{
    long z0, z1, z2, z3, z4, z5, z6, z7, c;
    const long *t;
    int i;
    /* byte i (0 first) is in chunk i/2: even i its high 8 trits,
     * odd i its low 8; a byte's high nibble is its top 4 trits */
    t = g->h[nibtab[__text(y[7], 0, 4) + 40]];
    z0 = t[0]; z1 = t[1]; z2 = t[2]; z3 = t[3];
    z4 = t[4]; z5 = t[5]; z6 = t[6]; z7 = t[7];
    for (i = 15; i >= 0; i--) {
        c = y[i / 2];
        if (i % 2) {   /* the chunk's low byte: nibbles at trits 0 and 4 */
            if (i != 15) GCM_STEP(g->h[nibtab[__text(c, 0, 4) + 40]]);
            GCM_STEP(g->h[nibtab[__text(c, 4, 4) + 40]]);
        } else {       /* its high byte: trits 8 and 12 */
            GCM_STEP(g->h[nibtab[__text(c, 8, 4) + 40]]);
            GCM_STEP(g->h[nibtab[__text(c, 12, 4) + 40]]);
        }
    }
    y[0] = z0; y[1] = z1; y[2] = z2; y[3] = z3;
    y[4] = z4; y[5] = z5; y[6] = z6; y[7] = z7;
}

static void load(long *w, const unsigned char *p)
{
    int i;
    for (i = 0; i < 8; i++) w[i] = ltc_trivm_t16[p[2 * i] * 256 + p[2 * i + 1]];
}

/* y = GHASH over p (n bytes, the last block padded with zeros) */
void ghash_add(struct ghash *g, long *y, const unsigned char *p, long n)
{
    unsigned char b[16];
    long w[8], off;
    int k;
    for (off = 0; off < n; off += 16) {
        if (n - off < 16) {
            memset(b, 0, 16);
            memcpy(b, p + off, n - off);
            load(w, b);
        } else load(w, p + off);
        for (k = 0; k < 8; k++) y[k] = __tmul(y[k], w[k]);
        mult(g, y);
    }
}

/* the tag: GHASH of the lengths in bits, XOR E(K, J0) */
void ghash_tag(struct ghash *g, long *y, long alen, long clen, const unsigned char *ej0, unsigned char *tag)
{
    long a = alen * 8, c = clen * 8, v;
    int k;
    y[0] = __tmul(y[0], ltc_trivm_t16[a / 4294967296L / 65536]);
    y[1] = __tmul(y[1], ltc_trivm_t16[a / 4294967296L % 65536]);
    y[2] = __tmul(y[2], ltc_trivm_t16[a % 4294967296L / 65536]);
    y[3] = __tmul(y[3], ltc_trivm_t16[a % 4294967296L % 65536]);
    y[4] = __tmul(y[4], ltc_trivm_t16[c / 4294967296L / 65536]);
    y[5] = __tmul(y[5], ltc_trivm_t16[c / 4294967296L % 65536]);
    y[6] = __tmul(y[6], ltc_trivm_t16[c % 4294967296L / 65536]);
    y[7] = __tmul(y[7], ltc_trivm_t16[c % 4294967296L % 65536]);
    mult(g, y);
    for (k = 0; k < 8; k++) {
        /* the chunk's 16-bit value from its trits, two bytes */
        v = (65535 - ((long)ltc_trivm_l8[__text(y[k], 0, 8)] + 256 * (long)ltc_trivm_l8[__text(y[k], 8, 8)])) / 2;
        tag[2 * k] = (unsigned char)(v / 256 ^ ej0[2 * k]);
        tag[2 * k + 1] = (unsigned char)(v % 256 ^ ej0[2 * k + 1]);
    }
}

#else /* the binary machines */

void ghash_zero(long *y)
{
    y[0] = y[1] = y[2] = y[3] = 0;
}

void ghash_init(struct ghash *g, const unsigned char *h)
{
    hwords(g->h, h);
#if defined(__x86_64__) && defined(__trinix__)
    /* H with each byte's bits reversed, the form PCLMULQDQ
     * multiplies in (ghashx.tas); made whether or not this CPU has
     * the instruction, 128 table-free bit turns at key setup */
    {
        static const unsigned char rev4[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
        int i;
        for (i = 0; i < 16; i++)
            g->hr[i] = (unsigned char)(rev4[h[i] & 15] * 16 + rev4[h[i] >> 4]);
    }
#endif
}

static void load(long *w, const unsigned char *p)
{
    int i;
    for (i = 0; i < 4; i++)
        w[i] = (((long)p[4 * i] * 256 + p[4 * i + 1]) * 256 + p[4 * i + 2]) * 256 + p[4 * i + 3];
}

/* z = z * x^4 + t */
static void step(long *z, const long *t)
{
    long rem = z[3] & 15;
    z[3] = ((z[3] >> 4) + ((z[2] & 15) << 28)) ^ t[3];
    z[2] = ((z[2] >> 4) + ((z[1] & 15) << 28)) ^ t[2];
    z[1] = ((z[1] >> 4) + ((z[0] & 15) << 28)) ^ t[1];
    z[0] = (z[0] >> 4) ^ (last4[rem] << 16) ^ t[0];
}

/* y = y * H */
static void mult(struct ghash *g, long *y)
{
    static const long sh[4] = { 24, 16, 8, 0 };
    long z[4], x[16];
    int i, k;
#if defined(__x86_64__) && defined(__trinix__)
    /* PCLMULQDQ where the CPU has it: the same product as the steps
     * below, in a handful of instructions and no key-dependent
     * table index; they stay as the fallback */
    if (GHASH_X86()) {
        unsigned char yb[16];
        for (i = 0; i < 16; i++) yb[i] = (unsigned char)((y[i / 4] >> sh[i % 4]) & 255);
        ghashx_mult(yb, g->hr);
        load(y, yb);
        return;
    }
#endif
    for (i = 0; i < 16; i++) x[i] = (y[i / 4] >> sh[i % 4]) & 255;
    for (k = 0; k < 4; k++) z[k] = g->h[x[15] & 15][k];
    for (i = 15; i >= 0; i--) {
        if (i != 15) step(z, g->h[x[i] & 15]);
        step(z, g->h[x[i] >> 4]);
    }
    for (k = 0; k < 4; k++) y[k] = z[k];
}

/* y = GHASH over p (n bytes, the last block padded with zeros) */
void ghash_add(struct ghash *g, long *y, const unsigned char *p, long n)
{
    unsigned char b[16];
    long w[4], off;
    int k;
    for (off = 0; off < n; off += 16) {
        if (n - off < 16) {
            memset(b, 0, 16);
            memcpy(b, p + off, n - off);
            load(w, b);
        } else load(w, p + off);
        for (k = 0; k < 4; k++) y[k] ^= w[k];
        mult(g, y);
    }
}

/* the tag: GHASH of the lengths in bits, XOR E(K, J0) */
void ghash_tag(struct ghash *g, long *y, long alen, long clen, const unsigned char *ej0, unsigned char *tag)
{
    static const long sh[4] = { 24, 16, 8, 0 };
    long a = alen * 8, c = clen * 8;
    int i;
    y[0] ^= a / 4294967296L;
    y[1] ^= a % 4294967296L;
    y[2] ^= c / 4294967296L;
    y[3] ^= c % 4294967296L;
    mult(g, y);
    for (i = 0; i < 16; i++)
        tag[i] = (unsigned char)(((y[i / 4] >> sh[i % 4]) & 255) ^ ej0[i]);
}

#endif
