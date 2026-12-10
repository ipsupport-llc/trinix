/* SHA-512 compression with RV64's native unsigned 64-bit arithmetic.
 * crypt.c keeps the shared state and constants in pairs of 32-bit
 * values, high half first. */
#include <stdint.h>

#define ROR(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

static uint64_t word64(long hi, long lo)
{
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

static void compress(struct sha *h)
{
    uint64_t w[80], v[8];
    for (int i = 0; i < 16; i++) {
        uint64_t x = 0;
        for (int j = 0; j < 8; j++) x = (x << 8) | (uint64_t)h->buf[8 * i + j];
        w[i] = x;
    }
    for (int i = 16; i < 80; i++) {
        uint64_t x = w[i - 15], y = w[i - 2];
        uint64_t s0 = ROR(x, 1) ^ ROR(x, 8) ^ (x >> 7);
        uint64_t s1 = ROR(y, 19) ^ ROR(y, 61) ^ (y >> 6);
        w[i] = s1 + w[i - 7] + s0 + w[i - 16];
    }
    for (int i = 0; i < 8; i++) v[i] = word64(h->st[2 * i], h->st[2 * i + 1]);
    uint64_t a = v[0], b = v[1], c = v[2], d = v[3];
    uint64_t e = v[4], f = v[5], g = v[6], z = v[7];
    for (int i = 0; i < 80; i++) {
        uint64_t s0 = ROR(a, 28) ^ ROR(a, 34) ^ ROR(a, 39);
        uint64_t s1 = ROR(e, 14) ^ ROR(e, 18) ^ ROR(e, 41);
        uint64_t ch = (e & f) ^ (~e & g);
        uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint64_t t1 = z + s1 + ch + word64(K2[2 * i], K2[2 * i + 1]) + w[i];
        z = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + s0 + maj;
    }
    v[0] += a; v[1] += b; v[2] += c; v[3] += d;
    v[4] += e; v[5] += f; v[6] += g; v[7] += z;
    for (int i = 0; i < 8; i++) {
        h->st[2 * i] = (long)(v[i] >> 32);
        h->st[2 * i + 1] = (long)(v[i] & 0xffffffffUL);
    }
}

#undef ROR
