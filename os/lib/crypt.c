/* crypt.c - password hashes: SHA-512-crypt ("$6$", Drepper's
 * specification, as glibc and OpenSSH systems have them), and the
 * old "tri1$" hash so existing /etc/passwd entries still log in.
 *
 * New hashes (crypt_newsalt) take the specification's default of 5000
 * rounds: with SHA-512 on trits (below) that is some 330 million
 * instructions, about two seconds a login. "$6$rounds=N$" (N >= 1000)
 * chooses another count.
 *
 * SHA-512 here is the trit form of ports/crypto's libtomcrypt port
 * (TRINIX.md there): C's & | ^ are helper calls under trc, so the bits
 * of a 64-bit word are kept as trits in four words (TMUL is xor, TMAX
 * and, TMIN or) and added in two binary 32-bit halves. The trit
 * operations come from <tern.h>. That is trivm's form only: a binary
 * machine (riscv64, x86_64) compresses with native 64-bit words
 * (arch/MACHINE/sha512.h). x86_64 once took the trit form too, the
 * header beside it never included: 5000 rounds of SHA-512 emulated in
 * trits made passwd and login take some ten seconds on a 3.5 GHz CPU. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(__riscv) || defined(__x86_64__)
#define SHA_NATIVE 1                    /* a binary machine: 64-bit words */
#endif

#ifndef SHA_NATIVE
#include <tern.h>
#endif

#ifndef SHA_NATIVE
#define ONES 21523360L                  /* sixteen +1 trits: 16 zero bits */
#define M32 4294967296L

/* l8's entries reach +-255: a tryte on trivm, more than a byte elsewhere */
#ifdef __trivm__
typedef signed char l8_t;
#else
typedef short l8_t;
#endif

static long *t16;                       /* the 16 trits of each 16-bit value */
static l8_t *l8;                        /* sum t_i 2^i of an 8-trit field */

static int tables(void)
{
    long p, k, v, t, d, t8[256];
    static l8_t *l8tab;
    if (t16) return 0;
    t16 = malloc(65536 * sizeof(long));
    l8tab = malloc(6561 * sizeof(l8_t));
    if (!t16 || !l8tab) { free(t16); t16 = 0; return -1; }
    l8 = l8tab + 3280;
    t8[0] = 3280;                       /* bit i of a byte is the trit 1 - 2 b_i at 3^i */
    for (k = 0, p = 1, v = 1; k < 8; k++, p *= 3, v *= 2)
        for (t = v; t < 2 * v; t++) t8[t] = t8[t - v] - 2 * p;
    for (k = 0; k < 65536; k++) t16[k] = t8[k / 256] * 6561 + t8[k % 256];
    l8[0] = 0;
    for (t = 1; t <= 3280; t++) {
        d = t % 3;
        if (d == 2) d = -1;
        l8[t] = (l8_t)(d + 2 * l8[(t - d) / 3]);
        l8[-t] = (l8_t)-l8[t];
    }
    return 0;
}

#endif

static const long K2[160] = {                /* the round constants, (hi, lo) */
    1116352408L, 3609767458L, 1899447441L, 602891725L, 3049323471L, 3964484399L,
    3921009573L, 2173295548L, 961987163L, 4081628472L, 1508970993L, 3053834265L,
    2453635748L, 2937671579L, 2870763221L, 3664609560L, 3624381080L, 2734883394L,
    310598401L, 1164996542L, 607225278L, 1323610764L, 1426881987L, 3590304994L,
    1925078388L, 4068182383L, 2162078206L, 991336113L, 2614888103L, 633803317L,
    3248222580L, 3479774868L, 3835390401L, 2666613458L, 4022224774L, 944711139L,
    264347078L, 2341262773L, 604807628L, 2007800933L, 770255983L, 1495990901L,
    1249150122L, 1856431235L, 1555081692L, 3175218132L, 1996064986L, 2198950837L,
    2554220882L, 3999719339L, 2821834349L, 766784016L, 2952996808L, 2566594879L,
    3210313671L, 3203337956L, 3336571891L, 1034457026L, 3584528711L, 2466948901L,
    113926993L, 3758326383L, 338241895L, 168717936L, 666307205L, 1188179964L,
    773529912L, 1546045734L, 1294757372L, 1522805485L, 1396182291L, 2643833823L,
    1695183700L, 2343527390L, 1986661051L, 1014477480L, 2177026350L, 1206759142L,
    2456956037L, 344077627L, 2730485921L, 1290863460L, 2820302411L, 3158454273L,
    3259730800L, 3505952657L, 3345764771L, 106217008L, 3516065817L, 3606008344L,
    3600352804L, 1432725776L, 4094571909L, 1467031594L, 275423344L, 851169720L,
    430227734L, 3100823752L, 506948616L, 1363258195L, 659060556L, 3750685593L,
    883997877L, 3785050280L, 958139571L, 3318307427L, 1322822218L, 3812723403L,
    1537002063L, 2003034995L, 1747873779L, 3602036899L, 1955562222L, 1575990012L,
    2024104815L, 1125592928L, 2227730452L, 2716904306L, 2361852424L, 442776044L,
    2428436474L, 593698344L, 2756734187L, 3733110249L, 3204031479L, 2999351573L,
    3329325298L, 3815920427L, 3391569614L, 3928383900L, 3515267271L, 566280711L,
    3940187606L, 3454069534L, 4118630271L, 4000239992L, 116418474L, 1914138554L,
    174292421L, 2731055270L, 289380356L, 3203993006L, 460393269L, 320620315L,
    685471733L, 587496836L, 852142971L, 1086792851L, 1017036298L, 365543100L,
    1126000580L, 2618297676L, 1288033470L, 3409855158L, 1501505948L, 4234509866L,
    1607167915L, 987167468L, 1816402316L, 1246189591L
};

struct sha { long st[16], len; int nbuf; int buf[128]; };

#if defined(__riscv)
#include "arch/riscv64/sha512.h"
#elif defined(__x86_64__)
#include "arch/x86_64/sha512.h"
#else
#define RL(lo, hi, r) t_ins(t_shl(lo, -(r)), hi, 16 - (r), r)
#define CONS2(x, y, z) z = t_mul(x, y); z = t_max(z, 0); x = t_mul(x, z);
#define L32(s, lo, hi, y) \
    s = l8[t_ext(hi, 8, 8)]; y = l8[t_ext(hi, 0, 8)]; s = s * 256; s = s + y; \
    y = l8[t_ext(lo, 8, 8)]; s = s * 256; s = s + y; \
    y = l8[t_ext(lo, 0, 8)]; s = s * 256; s = s + y;
#define TRI64(p, o, lo, hi, y) \
    p[o + 4] = lo; p[o + 5] = hi; \
    y = lo % 65536; y = t16[y]; p[o] = y; y = lo / 65536; y = t16[y]; p[o + 1] = y; \
    y = hi % 65536; y = t16[y]; p[o + 2] = y; y = hi / 65536; y = t16[y]; p[o + 3] = y;

/* W[16..79], then W + K (as libtomcrypt's port) */
static void schedule(long *p)
{
    long q0, q1, q2, q3, x0, x1, x2, x3, u0, u1, u2, u3, y, lo, hi, *end = p + 8 * 80;
    const long *k = K2;
    for (p += 8 * 16; p < end; p += 8) {
        q0 = p[-16]; q1 = p[-15]; q2 = p[-14]; q3 = p[-13];
        x0 = RL(q1, q2, 3); y = RL(q3, q0, 13); x0 = t_mul(x0, y); y = RL(q0, q1, 6); x0 = t_mul(x0, y);
        x1 = RL(q2, q3, 3); y = RL(q0, q1, 13); x1 = t_mul(x1, y); y = RL(q1, q2, 6); x1 = t_mul(x1, y);
        x2 = RL(q3, q0, 3); y = RL(q1, q2, 13); x2 = t_mul(x2, y); y = RL(q2, q3, 6); x2 = t_mul(x2, y);
        x3 = RL(q0, q1, 3); y = RL(q2, q3, 13); x3 = t_mul(x3, y); y = RL(q3, ONES, 6); x3 = t_mul(x3, y);
        q0 = p[-120]; q1 = p[-119]; q2 = p[-118]; q3 = p[-117];
        u0 = RL(q0, q1, 1); y = RL(q0, q1, 8); u0 = t_mul(u0, y); y = RL(q0, q1, 7); u0 = t_mul(u0, y);
        u1 = RL(q1, q2, 1); y = RL(q1, q2, 8); u1 = t_mul(u1, y); y = RL(q1, q2, 7); u1 = t_mul(u1, y);
        u2 = RL(q2, q3, 1); y = RL(q2, q3, 8); u2 = t_mul(u2, y); y = RL(q2, q3, 7); u2 = t_mul(u2, y);
        u3 = RL(q3, q0, 1); y = RL(q3, q0, 8); u3 = t_mul(u3, y); y = RL(q3, ONES, 7); u3 = t_mul(u3, y);
        CONS2(x0, u0, y) CONS2(x1, u1, y) CONS2(x2, u2, y) CONS2(x3, u3, y)
        L32(lo, x0, x1, y) L32(hi, x2, x3, y)
        lo = M32 - 1 - lo; hi = M32 - 1 - hi;
        y = p[-52]; lo = lo + y; y = p[-124]; lo = lo + y;
        y = p[-51]; hi = hi + y; y = p[-123]; hi = hi + y;
        y = lo / M32; lo = lo - y * M32; hi = hi + y; hi = hi % M32;
        TRI64(p, 0, lo, hi, y)
    }
    for (p = end - 8 * 80; p < end; p += 8, k += 2) {
        lo = p[4] + k[1];
        hi = p[5] + k[0];
        y = lo / M32;
        p[6] = lo - y * M32;
        p[7] = hi + y;
    }
}

static void rounds(long *pa, long *pe, long *pw)
{
    long q0, q1, q2, q3, x0, x1, x2, x3, u, y, lo, hi, tl, th, *end = pa + 6 * 80;
    for (; pa < end; pa += 6, pe += 6, pw += 8) {
        q0 = pe[18]; q1 = pe[19]; q2 = pe[20]; q3 = pe[21];      /* Sigma1(e) */
        x0 = RL(q0, q1, 14); y = RL(q1, q2, 2); x0 = t_mul(x0, y); y = RL(q2, q3, 9); x0 = t_mul(x0, y);
        x1 = RL(q1, q2, 14); y = RL(q2, q3, 2); x1 = t_mul(x1, y); y = RL(q3, q0, 9); x1 = t_mul(x1, y);
        x2 = RL(q2, q3, 14); y = RL(q3, q0, 2); x2 = t_mul(x2, y); y = RL(q0, q1, 9); x2 = t_mul(x2, y);
        x3 = RL(q3, q0, 14); y = RL(q0, q1, 2); x3 = t_mul(x3, y); y = RL(q1, q2, 9); x3 = t_mul(x3, y);
        u = pe[6]; y = pe[12]; y = t_mul(y, u); y = t_max(q0, y); u = t_mul(u, y); CONS2(x0, u, y)
        u = pe[7]; y = pe[13]; y = t_mul(y, u); y = t_max(q1, y); u = t_mul(u, y); CONS2(x1, u, y)
        u = pe[8]; y = pe[14]; y = t_mul(y, u); y = t_max(q2, y); u = t_mul(u, y); CONS2(x2, u, y)
        u = pe[9]; y = pe[15]; y = t_mul(y, u); y = t_max(q3, y); u = t_mul(u, y); CONS2(x3, u, y)
        L32(lo, x0, x1, y) L32(hi, x2, x3, y)
        lo = M32 - 1 - lo; hi = M32 - 1 - hi;
        y = pe[4]; lo = lo + y; y = pw[6]; lo = lo + y;
        y = pe[5]; hi = hi + y; y = pw[7]; hi = hi + y;
        tl = lo; th = hi;
        y = pa[4]; lo = lo + y; y = pa[5]; hi = hi + y;
        y = lo / M32; lo = lo - y * M32; hi = hi + y; hi = hi % M32;
        TRI64(pe, 24, lo, hi, y)
        q0 = pa[18]; q1 = pa[19]; q2 = pa[20]; q3 = pa[21];      /* Sigma0(a) */
        x0 = RL(q1, q2, 12); y = RL(q2, q3, 2); x0 = t_mul(x0, y); y = RL(q2, q3, 7); x0 = t_mul(x0, y);
        x1 = RL(q2, q3, 12); y = RL(q3, q0, 2); x1 = t_mul(x1, y); y = RL(q3, q0, 7); x1 = t_mul(x1, y);
        x2 = RL(q3, q0, 12); y = RL(q0, q1, 2); x2 = t_mul(x2, y); y = RL(q0, q1, 7); x2 = t_mul(x2, y);
        x3 = RL(q0, q1, 12); y = RL(q1, q2, 2); x3 = t_mul(x3, y); y = RL(q1, q2, 7); x3 = t_mul(x3, y);
        u = pa[12]; y = t_min(q0, u); u = t_max(q0, u); lo = pa[6]; y = t_max(y, lo); u = t_min(u, y); CONS2(x0, u, y)
        u = pa[13]; y = t_min(q1, u); u = t_max(q1, u); lo = pa[7]; y = t_max(y, lo); u = t_min(u, y); CONS2(x1, u, y)
        u = pa[14]; y = t_min(q2, u); u = t_max(q2, u); lo = pa[8]; y = t_max(y, lo); u = t_min(u, y); CONS2(x2, u, y)
        u = pa[15]; y = t_min(q3, u); u = t_max(q3, u); lo = pa[9]; y = t_max(y, lo); u = t_min(u, y); CONS2(x3, u, y)
        L32(lo, x0, x1, y) L32(hi, x2, x3, y)
        lo = M32 - 1 - lo; hi = M32 - 1 - hi;
        lo = lo + tl; hi = hi + th;
        y = lo / M32; lo = lo - y * M32; hi = hi + y; hi = hi % M32;
        TRI64(pa, 24, lo, hi, y)
    }
}

static void compress(struct sha *h)
{
    static long W[80 * 8], A[84 * 6], E[84 * 6];
    long lo, hi, y, *p, *st = h->st;
    for (int i = 0; i < 16; i++) {
        hi = 0; lo = 0;
        for (int j = 0; j < 4; j++) hi = hi * 256 + h->buf[8 * i + j];
        for (int j = 4; j < 8; j++) lo = lo * 256 + h->buf[8 * i + j];
        p = W + 8 * i;
        TRI64(p, 0, lo, hi, y)
    }
    schedule(W);
    for (int i = 0; i < 4; i++) {
        hi = st[2 * (3 - i)]; lo = st[2 * (3 - i) + 1];
        p = A + 6 * i;
        TRI64(p, 0, lo, hi, y)
        hi = st[2 * (7 - i)]; lo = st[2 * (7 - i) + 1];
        p = E + 6 * i;
        TRI64(p, 0, lo, hi, y)
    }
    rounds(A, E, W);
    for (int i = 0; i < 4; i++) {
        lo = st[2 * (3 - i) + 1] + A[6 * (80 + i) + 4];
        hi = st[2 * (3 - i)] + A[6 * (80 + i) + 5] + lo / M32;
        st[2 * (3 - i)] = hi % M32;
        st[2 * (3 - i) + 1] = lo % M32;
        lo = st[2 * (7 - i) + 1] + E[6 * (80 + i) + 4];
        hi = st[2 * (7 - i)] + E[6 * (80 + i) + 5] + lo / M32;
        st[2 * (7 - i)] = hi % M32;
        st[2 * (7 - i) + 1] = lo % M32;
    }
}

#endif

static void sha_init(struct sha *h)
{
    static const long iv[16] = {
        1779033703L, 4089235720L, 3144134277L, 2227873595L, 1013904242L, 4271175723L,
        2773480762L, 1595750129L, 1359893119L, 2917565137L, 2600822924L, 725511199L,
        528734635L, 4215389547L, 1541459225L, 327033209L
    };
    for (int i = 0; i < 16; i++) h->st[i] = iv[i];
    h->len = 0;
    h->nbuf = 0;
}

/* bytes, one per char, taken modulo 256 */
static void sha_add(struct sha *h, const char *s, long n)
{
    for (long i = 0; i < n; i++) {
        long b = s[i] % 256;
        h->buf[h->nbuf++] = (int)(b < 0 ? b + 256 : b);
        if (h->nbuf == 128) { compress(h); h->nbuf = 0; }
    }
    h->len += n;
}

static void sha_done(struct sha *h, char *out)
{
    long bits = h->len * 8;
    h->buf[h->nbuf++] = 0x80;
    if (h->nbuf > 112) {
        while (h->nbuf < 128) h->buf[h->nbuf++] = 0;
        compress(h);
        h->nbuf = 0;
    }
    while (h->nbuf < 120) h->buf[h->nbuf++] = 0;
    for (int i = 127; i >= 120; i--) { h->buf[i] = (int)(bits % 256); bits /= 256; }
    compress(h);
    for (int i = 0; i < 16; i++) {
        long w = h->st[i];
        for (int j = 3; j >= 0; j--) { out[4 * i + j] = (char)(w % 256); w /= 256; }
    }
}

static const char b64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static char *sha512_crypt(const char *key, const char *setting)
{
    static char out[160];
    char a[64], dp[64], ds[64], *pp, ss[16], salt[17];
    struct sha h;
    long kl = (long)strlen(key), sl = 0, r = 5000, i;
    int custom = 0;
    const char *s = setting + 3;
    if (!strncmp(s, "rounds=", 7)) {
        char *e;
        r = strtol(s + 7, &e, 10);
        if (*e != '$') return 0;
        if (r < 1000) r = 1000;
        if (r > 999999999) r = 999999999;
        custom = 1;
        s = e + 1;
    }
    while (s[sl] && s[sl] != '$' && sl < 16) { salt[sl] = s[sl]; sl++; }
    salt[sl] = 0;
#ifndef SHA_NATIVE
    if (tables() < 0) return 0;
#endif
    pp = malloc(kl + 1);
    if (!pp) return 0;
    sha_init(&h); sha_add(&h, key, kl); sha_add(&h, salt, sl); sha_add(&h, key, kl); sha_done(&h, a);
    struct sha c;
    sha_init(&c); sha_add(&c, key, kl); sha_add(&c, salt, sl);
    for (i = kl; i > 64; i -= 64) sha_add(&c, a, 64);
    sha_add(&c, a, i);
    for (i = kl; i > 0; i /= 2) {
        if (i % 2) sha_add(&c, a, 64); else sha_add(&c, key, kl);
    }
    sha_done(&c, a);
    sha_init(&h);
    for (i = 0; i < kl; i++) sha_add(&h, key, kl);
    sha_done(&h, dp);
    for (i = 0; i < kl; i++) pp[i] = dp[i % 64];
    sha_init(&h);
    long times = 16 + (a[0] % 256 + 256) % 256;
    for (i = 0; i < times; i++) sha_add(&h, salt, sl);
    sha_done(&h, ds);
    for (i = 0; i < sl; i++) ss[i] = ds[i];
    for (i = 0; i < r; i++) {
        sha_init(&c);
        if (i % 2) sha_add(&c, pp, kl); else sha_add(&c, a, 64);
        if (i % 3) sha_add(&c, ss, sl);
        if (i % 7) sha_add(&c, pp, kl);
        if (i % 2) sha_add(&c, a, 64); else sha_add(&c, pp, kl);
        sha_done(&c, a);
    }
    memset(pp, 0, kl);
    free(pp);
    int n = custom ? snprintf(out, sizeof out, "$6$rounds=%ld$%s$", r, salt) : snprintf(out, sizeof out, "$6$%s$", salt);
    for (int k = 0; k <= 21; k++) {
        int t0 = k, t1 = k + 21, t2 = k + 42, m = 4;
        if (k % 3 == 1) { t0 = k + 21; t1 = k + 42; t2 = k; }
        if (k % 3 == 2) { t0 = k + 42; t1 = k; t2 = k + 21; }
        long w;
        if (k == 21) { w = (a[63] % 256 + 256) % 256; m = 2; }
        else w = ((a[t0] % 256 + 256) % 256) * 65536 + ((a[t1] % 256 + 256) % 256) * 256 + (a[t2] % 256 + 256) % 256;
        for (int j = 0; j < m; j++) { out[n++] = b64[w % 64]; w /= 64; }
    }
    out[n] = 0;
    memset(a, 0, sizeof a);
    return out;
}

/* the old toy hash, kept so "tri1$" entries in /etc/passwd still work */
static char *tri1_crypt(char *key, char *salt)
{
    static char out[64];
    char s[16];
    int n = 0;
    if (!strncmp(salt, "tri1$", 5)) salt += 5;
    while (salt[n] && salt[n] != '$' && n < 8) { s[n] = salt[n]; n++; }
    s[n] = 0;
    long h = 7, g = 3;
    for (int round = 0; round < 729; round++) {
        for (char *p = s; *p; p++) h = (h * 131 + *p + round) % 1000000007L;
        for (char *p = key; *p; p++) {
            h = (h * 137 + *p) % 1000000007L;
            g = (g * 139 + h) % 998244353L;
        }
    }
    snprintf(out, sizeof out, "tri1$%s$%ld%ld", s, h, g);
    return out;
}

char *crypt(char *key, char *salt)
{
    if (!strncmp(salt, "$6$", 3)) return sha512_crypt(key, salt);
    return tri1_crypt(key, salt);
}

/* a setting for a new password: "$6$" and 16 random salt characters
 * from /dev/urandom */
char *crypt_newsalt(void)
{
    static char s[24];
    char r[16];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, r, 16) != 16) { if (fd >= 0) close(fd); return 0; }
    close(fd);
    strcpy(s, "$6$");
    int n = (int)strlen(s);
    for (int i = 0; i < 16; i++) s[n++] = b64[((r[i] % 64) + 64) % 64];
    s[n++] = '$';
    s[n] = 0;
    return s;
}
