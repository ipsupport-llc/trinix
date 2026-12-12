/* jhcrypto.c - /dev/crypto (crypto(4)) on the JH7110: its crypto engine's
 * AES (ECB, CBC, CTR, GCM), fed by the engine's own PL080 DMA.
 *
 * The engine (StarFive's, Linux's drivers/crypto/starfive): ALG_CR at 0
 * (bit 0 start, 1 AES DMA, 8 clear), its FIFO at 4, the DMA lengths at
 * 0x10 and 0x14; the AES at 0x100: the data register, KEY0..7, CSR
 * (0 decrypt, 2-1 key size, 3 busy, 5 key ready, 6 reset, 11-9 mode, 12
 * GCM start, 13 GCM done), IV0..3, NONCE0..3 (GCM's additional data in,
 * its tag out), ALEN0/1 and MLEN0/1 (high, low), IVLEN.
 *
 * The PL080 (ARM DDI 0196): channel 0 takes the engine's output to
 * memory, channel 1 its input from memory, 32-bit words, the engine on
 * AHB2, memory on AHB1. Found on the board (2026-12-11): it works with
 * bursts of 32 words into the engine and 4 out of it - other sizes stall
 * it - at any length of whole 16-byte blocks; 1 MB of AES-CTR in 17.6 ms
 * (58 MB/s; 8.6 fed by the CPU, 7.4 trinix's software). Its addresses
 * are 32 bits and the board's RAM goes past 4 GB, so it moves only the
 * bounce buffers below, which are in the kernel image (low RAM), and
 * the board's memory is coherent with it (no cache maintenance: checked
 * with lines of the output held in the cache).
 *
 * The hash unit (CRYPTO_HASH): SHACSR at 0x300 (0 start, 1 reset, 3
 * first block, 6-4 the algorithm, 8 final, 16 busy), its digest read
 * word by word from SHARDR (0x308); data by the PL080's channel 1 alone
 * with ALG_CR's hash DMA bit (3). Found on the board: ALG_CR must not
 * be cleared at once when a pass's DMA ends: a multi-pass hash went
 * wrong without a pause and was right with 50 us, at every length (3
 * bytes to 1 MB + 3); a pass may end inside a word (its exact length
 * in DMA_IN_LEN), but only the last: the driver holds back the 1-3
 * bytes of a partial word until more come or the hash ends. The hash's
 * state survives AES operations between its passes. 1 MB of SHA-256 or
 * SHA-512 in some 16 ms (65 MB/s; 9.4 and 21 in software).
 *
 * One operation at a time (the big kernel lock holds through the
 * ioctl): the key, the data and the engine's state are cleared after
 * each. A self-test (GCM, SP 800-38D test case 4) runs at the first use
 * and after anything goes wrong; a failing engine is left alone (ENXIO)
 * and programs use their own code. */
#include "../../kernel.h"
#ifdef __riscv
#include <sys/crypto.h>
#include "board.h"

#define ALG_CR 0x000
#define ALG_FIFO 0x004
#define DMA_IN_LEN 0x010
#define DMA_OUT_LEN 0x014
#define CR_START 1U
#define CR_AES_DMA 2U
#define CR_CLEAR 0x100U
#define AES_DIO 0x100
#define AES_KEY 0x104
#define AES_CSR 0x124
#define AES_IV 0x128
#define AES_NONCE 0x13c
#define AES_ALEN0 0x14c
#define AES_MLEN0 0x154
#define AES_IVLEN 0x15c
#define CSR_BUSY 8U
#define CSR_KRDY 32U
#define CSR_RST 64U
#define CSR_GCM_START 0x1000U
#define CSR_GCM_DONE 0x2000U
#define SHACSR 0x300
#define SHARDR 0x308
#define SHA_START 1U
#define SHA_RESET 2U
#define SHA_FIRST 8U
#define SHA_FINAL 0x100U
#define SHA_BUSY 0x10000U
#define CR_HASH_DMA 8U

#define DMA_TC_CLEAR 0x008
#define DMA_ERR_CLEAR 0x010
#define DMA_RAW_ERR 0x018
#define DMA_CONFIG 0x030
#define DMA_CH(n) (0x100 + 0x20 * (n))
#define CH_SRC 0x0
#define CH_DST 0x4
#define CH_LLI 0x8
#define CH_CTRL 0xc
#define CH_CFG 0x10
#define CFG_E 1U
#define CFG_ACTIVE (1U << 17)
#define CFG_HALT (1U << 18)
#define CHUNK 16256                     /* bytes a DMA pass: 4064 words, under the 4095 a channel counts */

static long eng, dma;                   /* mapped bases */
static int state;                       /* 0 not tried, 1 working, -1 failed its self-test */
static unsigned char inbuf[CRYPTO_MAX + 16] __attribute__((aligned(64)));
static unsigned char outbuf[CRYPTO_MAX + 16] __attribute__((aligned(64)));
static unsigned char aadbuf[CRYPTO_AAD_MAX + 16] __attribute__((aligned(16)));

static unsigned int rd(long o) { return rv_mmio_read(eng + o); }
static void wr(long o, unsigned int v) { rv_mmio_write(eng + o, v); }
static unsigned int drd(long o) { return rv_mmio_read(dma + o); }
static void dwr(long o, unsigned int v) { rv_mmio_write(dma + o, v); }
static unsigned int le(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24; }
static void put(unsigned char *p, unsigned int w) { p[0] = (unsigned char)w; p[1] = (unsigned char)(w >> 8); p[2] = (unsigned char)(w >> 16); p[3] = (unsigned char)(w >> 24); }

static int wait_csr(unsigned int mask, unsigned int want)
{
    long start = rv_time(), limit = rv_hw.timebase / 100;          /* 10 ms */
    while ((rd(AES_CSR) & mask) != want)
        if (rv_time() - start > limit) return -1;
    return 0;
}

/* the engine's state and key gone */
static void scrub(void)
{
    wr(AES_CSR, CSR_RST);
    for (int i = 0; i < 8; i++) wr(AES_KEY + 4 * i, 0);
    for (int i = 0; i < 4; i++) { wr(AES_IV + 4 * i, 0); wr(AES_NONCE + 4 * i, 0); }
    wr(AES_CSR, CSR_RST);
}

/* after a stall: both channels halted and off, the engine cleared */
static void recover(void)
{
    for (int ch = 0; ch < 2; ch++) dwr(DMA_CH(ch) + CH_CFG, drd(DMA_CH(ch) + CH_CFG) | CFG_HALT);
    long start = rv_time();
    while (((drd(DMA_CH(0) + CH_CFG) | drd(DMA_CH(1) + CH_CFG)) & CFG_ACTIVE) && rv_time() - start < rv_hw.timebase / 100) ;
    dwr(DMA_CH(0) + CH_CFG, 0);
    dwr(DMA_CH(1) + CH_CFG, 0);
    dwr(DMA_TC_CLEAR, 0xff);
    dwr(DMA_ERR_CLEAR, 0xff);
    wr(ALG_CR, CR_CLEAR);
    scrub();
}

/* n bytes (whole blocks, CHUNK at most) from inbuf + off through the
 * engine into outbuf + off */
static int pass(long off, long n)
{
    unsigned int words = (unsigned int)(n / 4), fifo = (unsigned int)(rv_hw.crypto + ALG_FIFO);
    unsigned int common = 2U << 18 | 2U << 21 | 1U << 28;          /* 32-bit both sides, privileged */
    dwr(DMA_TC_CLEAR, 3);
    dwr(DMA_ERR_CLEAR, 3);
    wr(ALG_CR, CR_START | CR_AES_DMA);
    wr(DMA_IN_LEN, (unsigned int)n);
    wr(DMA_OUT_LEN, (unsigned int)n);
    /* out of the engine: bursts of 4, memory incrementing, engine on AHB2 */
    dwr(DMA_CH(0) + CH_SRC, fifo);
    dwr(DMA_CH(0) + CH_DST, (unsigned int)(unsigned long)(outbuf + off));
    dwr(DMA_CH(0) + CH_LLI, 0);
    dwr(DMA_CH(0) + CH_CTRL, words | 1U << 12 | 1U << 15 | common | 1U << 27 | 1U << 24);
    dwr(DMA_CH(0) + CH_CFG, CFG_E | (unsigned int)rv_hw.sdma_rx << 1 | 2U << 11);
    /* into it: bursts of 32 */
    dwr(DMA_CH(1) + CH_SRC, (unsigned int)(unsigned long)(inbuf + off));
    dwr(DMA_CH(1) + CH_DST, fifo);
    dwr(DMA_CH(1) + CH_LLI, 0);
    dwr(DMA_CH(1) + CH_CTRL, words | 4U << 12 | 4U << 15 | common | 1U << 26 | 1U << 25);
    dwr(DMA_CH(1) + CH_CFG, CFG_E | (unsigned int)rv_hw.sdma_tx << 6 | 1U << 11);
    long start = rv_time(), limit = rv_hw.timebase / 20;           /* 50 ms; 16 KB takes 0.3 */
    while ((drd(DMA_CH(0) + CH_CFG) | drd(DMA_CH(1) + CH_CFG)) & CFG_E)
        if (rv_time() - start > limit) return -1;
    wr(ALG_CR, CR_CLEAR);
    return drd(DMA_RAW_ERR) & 3 ? -1 : 0;
}

/* the operation of a, its data in inbuf (len, padded with zeros to a
 * block) and aadbuf; out: outbuf, iv (CBC, CTR), tag (GCM). 0, or -1
 * when the engine failed */
static int run(struct crypto_aes *a, const unsigned char *key, unsigned char *iv, unsigned char *tag)
{
    unsigned int ks = a->keylen == 16 ? 0 : a->keylen == 24 ? 1 : 2;
    wr(AES_CSR, CSR_RST);
    wr(AES_CSR, (unsigned int)a->mode << 9 | ks << 1 | (unsigned int)a->op);
    for (int i = 0; i < a->keylen / 4; i++) wr(AES_KEY + 4 * i, le(key + 4 * i));
    if (wait_csr(CSR_KRDY, CSR_KRDY) < 0) return -1;
    if (a->mode == CRYPTO_GCM) {
        wr(AES_ALEN0, 0);
        wr(AES_ALEN0 + 4, (unsigned int)a->aadlen);
        wr(AES_MLEN0, 0);
        wr(AES_MLEN0 + 4, (unsigned int)a->len);
        wr(AES_IVLEN, 12);
        wr(AES_CSR, rd(AES_CSR) | CSR_GCM_START);
        if (wait_csr(CSR_GCM_DONE, CSR_GCM_DONE) < 0) return -1;
        for (int i = 0; i < 3; i++) wr(AES_IV + 4 * i, le(iv + 4 * i));
        if (wait_csr(CSR_GCM_DONE, CSR_GCM_DONE) < 0) return -1;
        for (long i = 0; i < a->aadlen; i += 16)
            for (int j = 0; j < 4; j++) wr(AES_NONCE + 4 * j, le(aadbuf + i + 4 * j));
        if (a->aadlen && wait_csr(CSR_GCM_DONE, CSR_GCM_DONE) < 0) return -1;
    } else if (a->mode != CRYPTO_ECB)
        for (int i = 0; i < 4; i++) wr(AES_IV + 4 * i, le(iv + 4 * i));
    long total = (a->len + 15) & ~15L;
    for (long off = 0; off < total; off += CHUNK)
        if (pass(off, total - off < CHUNK ? total - off : CHUNK) < 0) return -1;
    if (wait_csr(CSR_BUSY, 0) < 0) return -1;
    if (a->mode == CRYPTO_GCM)
        for (int i = 0; i < 4; i++) put(tag + 4 * i, rd(AES_NONCE + 4 * i));
    else if (a->mode != CRYPTO_ECB)
        for (int i = 0; i < 4; i++) put(iv + 4 * i, rd(AES_IV + 4 * i));
    return 0;
}

static int unhex(const char *s, unsigned char *o)
{
    int n = 0;
    for (; s[0] && s[1]; s += 2) {
        int h = s[0] <= '9' ? s[0] - '0' : s[0] - 'a' + 10, l = s[1] <= '9' ? s[1] - '0' : s[1] - 'a' + 10;
        o[n++] = (unsigned char)(h * 16 + l);
    }
    return n;
}

/* SP 800-38D test case 4 (the one the TLS port checks too): 0 when the
 * engine gives its text and tag */
static int self_test(void)
{
    static const char *ct_hex = "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
                                "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091";
    unsigned char key[16], iv[16], want[60], tag[16], wtag[16];
    struct crypto_aes a;
    unhex("feffe9928665731c6d6a8f9467308308", key);
    unhex("cafebabefacedbaddecaf888", iv);
    kmemset(inbuf, 0, 64);
    kmemset(aadbuf, 0, 32);
    unhex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
          "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", inbuf);
    unhex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aadbuf);
    unhex(ct_hex, want);
    unhex("5bc94fbc3221a5db94fae95ae7121a47", wtag);
    a.op = CRYPTO_ENCRYPT; a.mode = CRYPTO_GCM; a.keylen = 16; a.aadlen = 20; a.len = 60;
    int r = run(&a, key, iv, tag), bad = 0;
    for (int i = 0; i < 60; i++) bad |= outbuf[i] ^ want[i];
    for (int i = 0; i < 16; i++) bad |= tag[i] ^ wtag[i];
    if (r < 0) recover(); else scrub();
    kmemset(inbuf, 0, 64);
    kmemset(outbuf, 0, 64);
    kmemset(aadbuf, 0, 32);
    return r < 0 || bad ? -1 : 0;
}

/* a failure: cleared and tested again, up to three times (a stalled
 * transfer can leave a block in the engine that the next one gets) */
static void retest(void)
{
    for (int i = 0; i < 3; i++) {
        recover();
        if (self_test() == 0) { state = 1; return; }
    }
    state = -1;
    kprintf("crypto: the engine fails its self-test; programs use their own code\n");
}

static int start(void)
{
    if (state) return state > 0 ? 0 : -1;
    long crg = rv_io_va(rv_hw.crypto_crg);
    eng = rv_io_va(rv_hw.crypto);
    dma = rv_io_va(rv_hw.sdma);
    if (!crg || !eng || !dma || (unsigned long)outbuf + sizeof outbuf > 0x100000000UL ||
        (unsigned long)inbuf + sizeof inbuf > 0x100000000UL) { state = -1; return -1; }
    /* STG clocks 15 and 16 on, reset 3 deasserted (shared with the TRNG:
     * never asserted here) */
    for (int i = 15; i <= 16; i++) rv_mmio_write(crg + 4 * i, rv_mmio_read(crg + 4 * i) | 1U << 31);
    rv_mmio_write(crg + 0x74, rv_mmio_read(crg + 0x74) & ~(1U << 3));
    long t = rv_time();
    while (!(rv_mmio_read(crg + 0x78) & 1U << 3))
        if (rv_time() - t > rv_hw.timebase / 100) { state = -1; return -1; }
    dwr(DMA_CONFIG, 1);                 /* the PL080 on, both ports little-endian */
    if (self_test() == 0) state = 1;
    else retest();
    return state > 0 ? 0 : -1;
}

/* ---- the hash unit ---- */

static long hash_owner;                 /* the open file whose hash it is, 0: free */
static long hash_used;                  /* rv_time() of its last step */
static int hash_alg;
static unsigned char hash_carry[4];     /* a partial word held back */
static int hash_ncarry;

static int wait_sha(void)
{
    long st = rv_time(), limit = rv_hw.timebase / 100;
    while (rd(SHACSR) & SHA_BUSY)
        if (rv_time() - st > limit) return -1;
    return 0;
}

/* n bytes (CHUNK at most) of inbuf + off into the hash */
static int hash_pass(long off, long n)
{
    unsigned int words = (unsigned int)((n + 3) / 4), fifo = (unsigned int)(rv_hw.crypto + ALG_FIFO);
    dwr(DMA_TC_CLEAR, 3);
    dwr(DMA_ERR_CLEAR, 3);
    wr(ALG_CR, CR_START | CR_HASH_DMA);
    wr(DMA_IN_LEN, (unsigned int)n);
    dwr(DMA_CH(1) + CH_SRC, (unsigned int)(unsigned long)(inbuf + off));
    dwr(DMA_CH(1) + CH_DST, fifo);
    dwr(DMA_CH(1) + CH_LLI, 0);
    dwr(DMA_CH(1) + CH_CTRL, words | 4U << 12 | 4U << 15 | 2U << 18 | 2U << 21 | 1U << 28 | 1U << 26 | 1U << 25);
    dwr(DMA_CH(1) + CH_CFG, CFG_E | (unsigned int)rv_hw.sdma_tx << 6 | 1U << 11);
    long start = rv_time();
    while (drd(DMA_CH(1) + CH_CFG) & CFG_E)
        if (rv_time() - start > rv_hw.timebase / 20) return -1;
    start = rv_time();
    while (rv_time() - start < rv_hw.timebase / 20000) ;           /* 50 us: see above */
    wr(ALG_CR, CR_CLEAR);
    return drd(DMA_RAW_ERR) & 2 ? -1 : 0;
}

static void hash_drop(void)
{
    wr(SHACSR, SHA_RESET);
    hash_owner = 0;
    hash_ncarry = 0;
    kmemset(hash_carry, 0, sizeof hash_carry);
}

void arch_crypto_close(long owner)
{
    if (owner && owner == hash_owner) hash_drop();
}

static long hash_op(long owner, long va)
{
    struct crypto_hash h;
    if (copyin(cur, (char *)&h, va, sizeof h) < 0) return -EFAULT;
    long now = rv_time();
    if (h.op == CRYPTO_HASH_INIT) {
        if (h.alg != CRYPTO_SHA224 && h.alg != CRYPTO_SHA256 && h.alg != CRYPTO_SHA384 && h.alg != CRYPTO_SHA512) return -EINVAL;
        if (hash_owner && hash_owner != owner && now - hash_used < rv_hw.timebase) return -EBUSY;
        hash_drop();
        if (wait_sha() < 0) { retest(); return -EIO; }
        wr(SHACSR, (unsigned int)h.alg << 4 | SHA_START | SHA_FIRST);
        hash_owner = owner;
        hash_alg = (int)h.alg;
        hash_used = now;
        return 0;
    }
    if (hash_owner != owner) return -EIO;              /* none started, or taken over */
    hash_used = now;
    if (h.op == CRYPTO_HASH_UPDATE) {
        if (h.len < 0 || h.len > CRYPTO_MAX) return -EINVAL;
        long n = hash_ncarry + h.len;
        for (int i = 0; i < hash_ncarry; i++) inbuf[i] = hash_carry[i];
        if (h.len && copyin(cur, (char *)inbuf + hash_ncarry, h.data, h.len) < 0) return -EFAULT;
        long whole = n & ~3L;                          /* a partial word waits for the next */
        hash_ncarry = (int)(n - whole);
        for (int i = 0; i < hash_ncarry; i++) hash_carry[i] = inbuf[whole + i];
        int r = 0;
        for (long off = 0; off < whole && r == 0; off += CHUNK)
            r = hash_pass(off, whole - off < CHUNK ? whole - off : CHUNK);
        kmemset(inbuf, 0, n);
        if (r < 0) { hash_drop(); recover(); retest(); return -EIO; }
        return 0;
    }
    if (h.op != CRYPTO_HASH_FINAL) return -EINVAL;
    unsigned char d[64];
    int words = hash_alg == CRYPTO_SHA224 ? 7 : hash_alg == CRYPTO_SHA256 ? 8 : hash_alg == CRYPTO_SHA384 ? 12 : 16;
    int r = 0;
    if (hash_ncarry) {
        for (int i = 0; i < hash_ncarry; i++) inbuf[i] = hash_carry[i];
        r = hash_pass(0, hash_ncarry);
        kmemset(inbuf, 0, 4);
    }
    if (r == 0) {
        wr(SHACSR, (rd(SHACSR) & ~SHA_FIRST) | SHA_FINAL);
        r = wait_sha();
    }
    if (r == 0)
        for (int i = 0; i < words; i++) put(d + 4 * i, rd(SHARDR));
    hash_drop();
    if (r < 0) { recover(); retest(); return -EIO; }
    h.outlen = 4L * words;
    long err = copyout(cur, h.out, (char *)d, h.outlen) < 0 || copyout(cur, va, (char *)&h, sizeof h) < 0 ? -EFAULT : 0;
    kmemset(d, 0, sizeof d);
    return err;
}

int arch_crypto_present(void) { return rv_board && rv_hw.jh7110 && rv_hw.crypto && rv_hw.sdma && state >= 0; }

long arch_crypto_ioctl(long owner, long req, long va)
{
    struct crypto_aes a;
    unsigned char key[32], iv[16], tag[16], want[16];
    if (req != CRYPTO_AES && req != CRYPTO_HASH) return -EINVAL;
    if (!arch_crypto_present() || start() < 0) return -ENXIO;
    if (req == CRYPTO_HASH) return hash_op(owner, va);
    if (copyin(cur, (char *)&a, va, sizeof a) < 0) return -EFAULT;
    int gcm = a.mode == CRYPTO_GCM, ivlen = a.mode == CRYPTO_ECB ? 0 : gcm ? 12 : 16;
    if ((a.op != CRYPTO_ENCRYPT && a.op != CRYPTO_DECRYPT) ||
        (a.mode != CRYPTO_ECB && a.mode != CRYPTO_CBC && a.mode != CRYPTO_CTR && !gcm) ||
        (a.keylen != 16 && a.keylen != 24 && a.keylen != 32) ||
        a.len < 0 || a.len > CRYPTO_MAX || (!gcm && a.len == 0) ||
        ((a.mode == CRYPTO_ECB || a.mode == CRYPTO_CBC) && a.len % 16) ||
        a.aadlen < 0 || a.aadlen > CRYPTO_AAD_MAX || (!gcm && a.aadlen))
        return -EINVAL;
    if (copyin(cur, (char *)key, a.key, a.keylen) < 0 ||
        (ivlen && copyin(cur, (char *)iv, a.iv, ivlen) < 0) ||
        (a.aadlen && copyin(cur, (char *)aadbuf, a.aad, a.aadlen) < 0) ||
        (a.len && copyin(cur, (char *)inbuf, a.src, a.len) < 0) ||
        (gcm && a.op == CRYPTO_DECRYPT && copyin(cur, (char *)want, a.tag, 16) < 0)) {
        kmemset(key, 0, sizeof key);
        return -EFAULT;
    }
    long padded = (a.len + 15) & ~15L, apad = (a.aadlen + 15) & ~15L;
    kmemset(inbuf + a.len, 0, padded - a.len);
    kmemset(aadbuf + a.aadlen, 0, apad - a.aadlen);
    int r = run(&a, key, iv, tag);
    kmemset(key, 0, sizeof key);
    long err = 0;
    if (r < 0) {
        retest();
        err = -EIO;
    } else {
        scrub();
        a.verified = 1;
        if (gcm && a.op == CRYPTO_DECRYPT) {
            unsigned char diff = 0;
            for (int i = 0; i < 16; i++) diff |= tag[i] ^ want[i];
            a.verified = diff == 0;
        }
        if ((a.verified && a.len && copyout(cur, a.dst, (char *)outbuf, a.len) < 0) ||
            (ivlen == 16 && copyout(cur, a.iv, (char *)iv, 16) < 0) ||
            (gcm && a.op == CRYPTO_ENCRYPT && copyout(cur, a.tag, (char *)tag, 16) < 0) ||
            copyout(cur, va, (char *)&a, sizeof a) < 0)
            err = -EFAULT;
    }
    kmemset(inbuf, 0, padded);
    kmemset(outbuf, 0, padded);
    kmemset(aadbuf, 0, apad);
    kmemset(tag, 0, sizeof tag);
    return err;
}
#endif
