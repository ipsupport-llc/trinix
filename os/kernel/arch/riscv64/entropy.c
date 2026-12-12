/* Polled JH7110 entropy and one-shot seeds from the firmware's FDT. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"

#define RNG_CTRL 0x00
#define RNG_STAT 0x04
#define RNG_MODE 0x08
#define RNG_SMODE 0x0c
#define RNG_IE 0x10
#define RNG_EVENTS 0x14
#define RNG_WORDS 0x20
#define RNG_AUTO_REQUEST 0x60
#define RNG_AUTO_AGE 0x64
#define RNG_READY 1U
#define RNG_RESEEDED 2U
#define RNG_LOCKUP 16U
#define RNG_BUSY (3U << 30)
#define RNG_SEEDED (1U << 9)
#define RNG_256BIT (1U << 3)
#define RNG_NONCE (1U << 2)
#define CLOCK_ENABLE (1U << 31)
#define SEC_RESET (1U << 3)

static long trng;
static long failed;

/* A TCP SYN may have detected the fault without the BKL. */
void rv_random_report(void)
{
    if (arch_cas(&failed, 1, 0)) {
        kprintf("random: JH7110 TRNG stopped responding\n");
    }
}

static int wait_bits(long addr, unsigned int mask, unsigned int want, long ms)
{
    long start = rv_time(), limit = (rv_hw.timebase / 1000) * ms;
    do {
        if ((rv_mmio_read(addr) & mask) == want) return 0;
    } while (rv_time() - start < limit);
    return -1;
}

static int rng_command(unsigned int cmd, unsigned int done)
{
    if (wait_bits(trng + RNG_STAT, RNG_BUSY, 0, 10) < 0) return -1;
    rv_mmio_write(trng + RNG_EVENTS, done | RNG_LOCKUP);
    rv_mmio_write(trng + RNG_CTRL, cmd);
    return wait_bits(trng + RNG_EVENTS, done | RNG_LOCKUP, done, 10);
}

static int rng_start(void)
{
    if (!rv_hw.trng) return -1;
    long crg = rv_device_va(RV_STG_SLOT, rv_hw.trng_crg);
    for (int i = 15; i <= 16; i++) {
        long gate = crg + 4 * i;
        rv_mmio_write(gate, rv_mmio_read(gate) | CLOCK_ENABLE);
    }
    rv_mmio_write(crg + 0x74, rv_mmio_read(crg + 0x74) & ~SEC_RESET);
    if (wait_bits(crg + 0x78, SEC_RESET, SEC_RESET, 10) < 0) return -1;

    trng = rv_device_va(RV_TRNG_SLOT, rv_hw.trng);
    if (wait_bits(trng + RNG_STAT, RNG_BUSY, 0, 10) < 0) return -1;
    /* Keep the individual event enables and leave the IRQ output disabled. */
    rv_mmio_write(trng + RNG_IE, RNG_READY | RNG_RESEEDED | RNG_LOCKUP);
    rv_mmio_write(trng + RNG_AUTO_REQUEST, 0);
    rv_mmio_write(trng + RNG_AUTO_AGE, 0);
    rv_mmio_write(trng + RNG_SMODE, rv_mmio_read(trng + RNG_SMODE) & ~RNG_NONCE);
    rv_mmio_write(trng + RNG_MODE, rv_mmio_read(trng + RNG_MODE) | RNG_256BIT);
    if (rng_command(2, RNG_RESEEDED) < 0) return -1;
    return (rv_mmio_read(trng + RNG_STAT) & RNG_SEEDED) ? 0 : -1;
}

int rv_random_mix(unsigned int *key)
{
    if (!trng) return 0;
    if (rng_command(1, RNG_READY) < 0) {
        trng = 0;
        arch_cas(&failed, 0, 1);
        return 0;
    }
    unsigned int words[8], nonzero = 0;
    for (int i = 0; i < 8; i++) {
        words[i] = rv_mmio_read(trng + RNG_WORDS + 4 * i);
        nonzero |= words[i];
    }
    if (nonzero)
        for (int i = 0; i < 8; i++) key[i] ^= words[i];
    kmemset((char *)words, 0, sizeof words);
    return nonzero != 0;
}

static int consume(unsigned int *key, unsigned char *seed, long len)
{
    if (!seed) return 0;
    int nonzero = 0;
    for (long i = 0; i < len; i++) {
        unsigned int byte = seed[i];
        if (i < 32) {
            key[i / 4] ^= byte << (8 * (i % 4));
            nonzero |= byte != 0;
        }
        seed[i] = 0;
    }
    return nonzero;
}

const char *rv_random_seed(unsigned int *key)
{
    if (!rv_board) return 0;
    int rng = consume(key, rv_hw.rng_seed, rv_hw.rng_len);
    /* Mix the short fallback into a different key region. */
    int kaslr = consume(key + 6, rv_hw.kaslr_seed, rv_hw.kaslr_len == 8 ? 8 : 0);
    if (rng_start() == 0 && rv_random_mix(key)) return "seeded from JH7110 TRNG";
    trng = 0;
    if (rv_hw.trng) kprintf("random: JH7110 TRNG unavailable\n");
    if (rng && rv_hw.rng_len >= 32) return "seeded from FDT rng-seed";
    if (kaslr) return "seeded from FDT kaslr-seed (64 bits)";
    return 0;
}
#endif
