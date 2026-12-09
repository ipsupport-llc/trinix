/* jh7110crg.c - clocks, resets and power domains of the JH7110, named by
 * device-tree references (struct rv_ref from rv_fdt_ref).
 *
 * Every clock-and-reset unit (CRG) has one 32-bit register per clock at
 * 4 * index: bit 31 enables the gate, bits 29..24 select the parent of a
 * mux, the low bits hold a divider. Resets are bits in assert registers
 * (1: held in reset) with status registers beside them (1: released);
 * where they sit differs by unit. The PMU switches power domains on by
 * a request mask and an "encourage" handshake. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"

#define CLK_ENABLE (1U << 31)
#define CLK_MUX_SHIFT 24
#define CLK_MUX_MASK (0x3fU << CLK_MUX_SHIFT)

/* reset assert and status registers per unit (status = released) */
static int reset_regs(int kind, long *assert, long *status)
{
    switch (kind) {
    case RV_REF_SYSCRG:  *assert = 0x2f8; *status = 0x308; return 0;
    case RV_REF_AONCRG:  *assert = 0x38;  *status = 0x3c;  return 0;
    case RV_REF_STGCRG:  *assert = 0x74;  *status = 0x78;  return 0;
    case RV_REF_VOUTCRG: *assert = 0x48;  *status = 0x4c;  return 0;
    }
    return -1;
}

static int is_crg(int kind)
{
    return kind == RV_REF_SYSCRG || kind == RV_REF_AONCRG ||
           kind == RV_REF_STGCRG || kind == RV_REF_VOUTCRG;
}

static long clock_reg(struct rv_ref *clk)
{
    if (!is_crg(clk->kind) || !clk->base || clk->id < 0 || clk->id > 255) return 0;
    long va = rv_io_va(clk->base);
    return va ? va + 4 * clk->id : 0;
}

/* gate a clock on or off; a fixed clock is always on */
int rv_crg_clock(struct rv_ref *clk, int on)
{
    if (clk->kind == RV_REF_FIXED) return 0;
    long r = clock_reg(clk);
    if (!r) return -1;
    unsigned int v = rv_mmio_read(r);
    rv_mmio_write(r, on ? v | CLK_ENABLE : v & ~CLK_ENABLE);
    return 0;
}

int rv_crg_parent(struct rv_ref *clk, int parent)
{
    long r = clock_reg(clk);
    if (!r || parent < 0 || parent > 0x3f) return -1;
    unsigned int v = rv_mmio_read(r) & ~CLK_MUX_MASK;
    rv_mmio_write(r, v | (unsigned int)parent << CLK_MUX_SHIFT);
    return 0;
}

/* assert or release a reset; releasing waits for the status bit */
int rv_crg_reset(struct rv_ref *rst, int assert)
{
    long a, s;
    if (reset_regs(rst->kind, &a, &s) < 0 || !rst->base || rst->id < 0 || rst->id > 127) return -1;
    long va = rv_io_va(rst->base);
    if (!va) return -1;
    long bank = 4 * (rst->id / 32);
    unsigned int bit = 1U << (rst->id % 32);
    unsigned int v = rv_mmio_read(va + a + bank);
    rv_mmio_write(va + a + bank, assert ? v | bit : v & ~bit);
    for (int i = 0; i < 100000; i++) {
        int released = (rv_mmio_read(va + s + bank) & bit) != 0;
        if (released != assert) return 0;
    }
    return -1;
}

#define PMU_SW_TURN_ON 0x0c
#define PMU_SW_ENCOURAGE 0x44
#define PMU_CURR_POWER_MODE 0x80

/* power a PMU domain on (a no-op when it is on) */
int rv_pmu_on(struct rv_ref *domain)
{
    if (domain->kind != RV_REF_PMU || domain->id < 0 || domain->id > 31) return -1;
    long va = rv_io_va(domain->base);
    if (!va) return -1;
    unsigned int mask = 1U << domain->id;
    if (rv_mmio_read(va + PMU_CURR_POWER_MODE) & mask) return 0;
    rv_mmio_write(va + PMU_SW_TURN_ON, mask);
    rv_mmio_write(va + PMU_SW_ENCOURAGE, 0xff);
    rv_mmio_write(va + PMU_SW_ENCOURAGE, 0x05);
    rv_mmio_write(va + PMU_SW_ENCOURAGE, 0x50);
    for (int i = 0; i < 1000000; i++)
        if (rv_mmio_read(va + PMU_CURR_POWER_MODE) & mask) return 0;
    return -1;
}

#define CLK_DIV_MASK 0xffffffU

int rv_crg_divider(struct rv_ref *clk, int div)
{
    long r = clock_reg(clk);
    if (!r || div < 1 || div > 0xffffff) return -1;
    rv_mmio_write(r, (rv_mmio_read(r) & ~CLK_DIV_MASK) | (unsigned int)div);
    return 0;
}

/* The rate of PLL n (0..2) from its registers in the system syscon, at a
 * 24 MHz reference: fbdiv / prediv / 2^postdiv1, fraction ignored. */
long rv_jh7110_pll_rate(int n)
{
    static const struct { int cfg0, fb_shift; } pll[3] = { { 0x18, 0 }, { 0x24, 17 }, { 0x2c, 17 } };
    long base = rv_fdt_reg("starfive,jh7110-sys-syscon", 0, 0);
    if (!base && rv_fdt_reg("starfive,jh7110-clkgen", 0, 0))
        base = 0x13030000;              /* U-Boot's tree: a plain "syscon" there; the JH7110's */
    long va = base ? rv_io_va(base) : 0;
    if (!va || n < 0 || n > 2) return 0;
    unsigned int fb = n == 0 ? rv_mmio_read(va + 0x1c) & 0xfff : rv_mmio_read(va + pll[n].cfg0) >> pll[n].fb_shift & 0xfff;
    unsigned int post = rv_mmio_read(va + pll[n].cfg0 + 8 - (n == 0 ? 0 : 4)) >> 28 & 3;
    unsigned int pre = rv_mmio_read(va + pll[n].cfg0 + (n == 0 ? 12 : 8)) & 0x3f;
    if (!pre) return 0;
    return 24000000L * fb / pre >> post;
}
#endif
