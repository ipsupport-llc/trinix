/* random.c - /dev/random and /dev/urandom: a ChaCha20 generator.
 *
 * The emulator's ENTROPY register (docs/ISA.md) gives 32 bits from the
 * host's cryptographic random source on every read. Each read of
 * /dev/urandom first XORs 256 fresh bits from it into the key, then
 * makes ChaCha20 blocks (RFC 8439, 64-bit block counter, nonce 0): the
 * first block's first half becomes the next key ("fast key erasure":
 * what was handed out cannot be recomputed from the state), the
 * following blocks are the output, one byte (0..255) per tryte. The
 * kernel's own random numbers (krandom: TCP initial sequence numbers)
 * come from the same generator.
 *
 * SBI/FDT machines can also seed from a hardware TRNG or the boot
 * loader. Without a seed the fallback uses public timing data.
 */
#include "kernel.h"

typedef unsigned int u32;

static u32 key[8];
static u32 ctr_lo, ctr_hi;
static int host_entropy;
static int seeded;

#ifndef arch_random_seed
#define arch_random_seed(key) ((const char *)0)
#define arch_random_mix(key) 0
#endif
static u32 pool[16];
static int npool;

#define ROTL(x, n) (((x) << (n)) + ((x) >> (32 - (n))))
#define QR(a, b, c, d) \
    a += b; d ^= a; d = ROTL(d, 16); \
    c += d; b ^= c; b = ROTL(b, 12); \
    a += b; d ^= a; d = ROTL(d, 8); \
    c += d; b ^= c; b = ROTL(b, 7)

/* out = ChaCha20 block of the 16-word input state */
static void chacha_block(u32 *in, u32 *out)
{
    u32 x0 = in[0], x1 = in[1], x2 = in[2], x3 = in[3], x4 = in[4], x5 = in[5];
    u32 x6 = in[6], x7 = in[7], x8 = in[8], x9 = in[9], x10 = in[10], x11 = in[11];
    u32 x12 = in[12], x13 = in[13], x14 = in[14], x15 = in[15];
    for (int i = 0; i < 10; i++) {
        QR(x0, x4, x8, x12); QR(x1, x5, x9, x13); QR(x2, x6, x10, x14); QR(x3, x7, x11, x15);
        QR(x0, x5, x10, x15); QR(x1, x6, x11, x12); QR(x2, x7, x8, x13); QR(x3, x4, x9, x14);
    }
    out[0] = x0 + in[0]; out[1] = x1 + in[1]; out[2] = x2 + in[2]; out[3] = x3 + in[3];
    out[4] = x4 + in[4]; out[5] = x5 + in[5]; out[6] = x6 + in[6]; out[7] = x7 + in[7];
    out[8] = x8 + in[8]; out[9] = x9 + in[9]; out[10] = x10 + in[10]; out[11] = x11 + in[11];
    out[12] = x12 + in[12]; out[13] = x13 + in[13]; out[14] = x14 + in[14]; out[15] = x15 + in[15];
}

/* the next block of the generator's stream */
static void next_block(u32 *out)
{
    u32 in[16];
    in[0] = 0x61707865; in[1] = 0x3320646e; in[2] = 0x79622d32; in[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) in[4 + i] = key[i];
    in[12] = ctr_lo; in[13] = ctr_hi; in[14] = 0; in[15] = 0;
    chacha_block(in, out);
    ctr_lo++;
    if (ctr_lo == 0) ctr_hi++;
}

/* XOR 256 new bits into the key, then replace the key by the start of
 * a block of the stream */
static void rekey(void)
{
    u32 b[16];
    for (int i = 0; i < 8; i++) {
        if (host_entropy) key[i] ^= (u32)arch_entropy();
        else if (!seeded) key[i] ^= (u32)(clock_ms() * 2654435761L + arch_instret() * (i + 1));
    }
    if (!host_entropy) arch_random_mix(key);
    next_block(b);
    for (int i = 0; i < 8; i++) key[i] = b[i];
    kmemset((char *)b, 0, sizeof b);
}

void random_init(void)
{
    /* RFC 8439 2.3.2: key 00 01 .. 1f, counter 1, nonce 0:0x4a000000:0x09000000 */
    u32 in[16], out[16];
    in[0] = 0x61707865; in[1] = 0x3320646e; in[2] = 0x79622d32; in[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) in[4 + i] = (u32)(4 * i) + (u32)(4 * i + 1) * 256 + (u32)(4 * i + 2) * 65536 + (u32)(4 * i + 3) * 16777216;
    in[12] = 1; in[13] = 0x09000000; in[14] = 0x4a000000; in[15] = 0;
    chacha_block(in, out);
    if (out[0] != 0xe4e7f110 || out[7] != 0x4e6cd4c3 || out[15] != 0x4e3c50a2)
        panic("random: ChaCha20 self-test failed");
    for (int i = 0; i < 4; i++) if (arch_entropy() != 0) host_entropy = 1;
    const char *source = arch_random_seed(key);
    if (host_entropy) source = "seeded from the host's entropy";
    seeded = source != 0;
    rekey();
    kprintf("random: ChaCha20, %s\n", seeded ? source : "no firmware entropy: not secure");
}

/* Shared with TCP input. Never held across user access. */
static long rng_lock;

long krandom(void)
{
    net_take(&rng_lock, NET_LEAF);
    if (npool == 0) {
        rekey();
        next_block(pool);
        npool = 16;
    }
    long v = pool[--npool];
    pool[npool] = 0;
    net_drop(&rng_lock);
    return v;
}

long random_read(long va, long n)
{
    u32 b[16];
    char tmp[64];
    long done = 0;
    net_take(&rng_lock, NET_LEAF);
    rekey();
    net_drop(&rng_lock);
    while (done < n) {
        net_take(&rng_lock, NET_LEAF);
        next_block(b);
        net_drop(&rng_lock);
        long k = n - done < 64 ? n - done : 64;
        for (long i = 0; i < k; i++) {
            u32 w = b[i / 4];
            for (long s = i % 4; s > 0; s--) w = w / 256;
            tmp[i] = (char)(w % 256);
        }
        if (copyout(cur, va + done, tmp, k) < 0) { done = done ? done : -EFAULT; break; }
        done += k;
    }
    kmemset((char *)b, 0, sizeof b);
    kmemset(tmp, 0, sizeof tmp);
    net_take(&rng_lock, NET_LEAF);
    rekey();                          /* nothing handed out can be recomputed */
    net_drop(&rng_lock);
    return done;
}
