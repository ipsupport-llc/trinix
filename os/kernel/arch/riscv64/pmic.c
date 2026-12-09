/* pmic.c - the VisionFive 2's power management IC and the CPU clock:
 * 1.5 GHz, as Linux runs it, unless bootargs say cpumhz=1000.
 *
 * The PMIC is an X-Powers AXP15060 at I2C address 0x36 on the JH7110's
 * I2C5, a Synopsys DesignWare I2C master (OpenSBI uses the same bus for
 * the board's power-off). Its DCDC2 is the CPU rail ("vdd_cpu" in the
 * JH7110 device trees): register 0x14, bits 6..0 the voltage, 500 mV
 * + 10 mV a step up to 1200 mV (selectors 0..70), then 1220 mV + 20 mV
 * a step up to 1540 mV (71..87) - Linux's axp20x-regulator.c.
 *
 * The CPU core clock comes from PLL0 (SYSCRG's CPU_ROOT, bit 24) over
 * a divider. U-Boot leaves PLL0 at 1 GHz. The JH7110's operating
 * points (Linux's jh7110.dtsi) give 1.5 GHz at 1.04 V and nothing
 * above 750 MHz below that voltage, so the rail goes up first, read
 * back, then the CPU runs from the 24 MHz oscillator while PLL0 is set
 * to 24 MHz * 125 / 2 (integer mode: fbdiv 125, prediv 2, postdiv1 0,
 * Linux's clk-starfive-jh7110-pll.c table) and settles, then from PLL0
 * again. This runs at boot before any module: PLL0 also feeds the
 * Ethernet transmit clock's divider (gmacclk.c), which the gmac module
 * computes from PLL0's rate when it loads. cpumhz=1000 leaves U-Boot's
 * 1 GHz (a board without a heat sink, or to compare); either way the
 * kernel reports the rail and the clock, and thermal.c halves the
 * clock from 85 C. With a heat sink six minutes of all four cores at
 * 1.5 GHz level off at 57.5 C (docs/BOARDS.md). */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "power.h"

#define IC_CON 0x00
#define IC_TAR 0x04
#define IC_DATA_CMD 0x10
#define IC_SS_SCL_HCNT 0x14
#define IC_SS_SCL_LCNT 0x18
#define IC_INTR_MASK 0x30
#define IC_RAW_INTR_STAT 0x34
#define IC_CLR_TX_ABRT 0x54
#define IC_ENABLE 0x6c
#define IC_STATUS 0x70
#define IC_RXFLR 0x78
#define IC_ENABLE_STATUS 0x9c
#define CMD_READ 0x100
#define CMD_STOP 0x200
#define ST_ACTIVITY 1
#define ST_TFE 4
#define RAW_TX_ABRT 0x40

#define AXP_ADDR 0x36
#define AXP_DCDC2 0x14
#define SEL_1040MV 0x36

#define CPU_ROOT 0                      /* SYSCRG: bit 24 selects PLL0, else the oscillator */
#define CPU_CORE 4
#define PLL0_PD 0x18                    /* syscon: DACPD bit 24, DSMPD bit 25 */
#define PLL0_FBDIV 0x1c                 /* bits 11..0 */
#define PLL0_FRAC 0x20                  /* POSTDIV1 in bits 29..28 */
#define PLL0_PREDIV 0x24                /* bits 5..0 */

static long i2c;                        /* I2C5's registers; 0: not up */

static void delay_us(long us)
{
    long until = rv_time() + rv_hw.timebase / 1000000 * us + 1;
    while (rv_time() < until) ;
}

static int i2c_wait(unsigned int mask, int want, long us)
{
    long until = rv_time() + rv_hw.timebase / 1000000 * us;
    while (rv_time() < until) {
        if (rv_mmio_read(i2c + IC_RAW_INTR_STAT) & RAW_TX_ABRT) {
            (void)rv_mmio_read(i2c + IC_CLR_TX_ABRT);
            return -1;                  /* no acknowledge: no such device or register */
        }
        if (((rv_mmio_read(i2c + IC_STATUS) & mask) != 0) == want) return 0;
    }
    return -1;
}

static int i2c_up(long crg)
{
    if (i2c) return 0;
    if (!rv_pmic_i2c_ready(crg)) return -1;
    long va = rv_io_va(JH7110_I2C5_BASE);
    if (!va) return -1;
    rv_mmio_write(va + IC_ENABLE, 0);
    for (int i = 0; i < 1000 && rv_mmio_read(va + IC_ENABLE_STATUS) & 1; i++) delay_us(10);
    rv_mmio_write(va + IC_CON, 0x63);   /* master, standard speed, restart on, slave off */
    rv_mmio_write(va + IC_TAR, AXP_ADDR);
    rv_mmio_write(va + IC_SS_SCL_HCNT, 250);   /* 100 kHz or slower from up to 50 MHz */
    rv_mmio_write(va + IC_SS_SCL_LCNT, 300);
    rv_mmio_write(va + IC_INTR_MASK, 0);
    rv_mmio_write(va + IC_ENABLE, 1);
    i2c = va;
    return 0;
}

static int pmic_read(int reg)
{
    while (rv_mmio_read(i2c + IC_RXFLR)) (void)rv_mmio_read(i2c + IC_DATA_CMD);
    rv_mmio_write(i2c + IC_DATA_CMD, (unsigned int)reg);
    rv_mmio_write(i2c + IC_DATA_CMD, CMD_READ | CMD_STOP);
    long until = rv_time() + rv_hw.timebase / 100;     /* 10 ms */
    while (!rv_mmio_read(i2c + IC_RXFLR)) {
        if (rv_mmio_read(i2c + IC_RAW_INTR_STAT) & RAW_TX_ABRT) { (void)rv_mmio_read(i2c + IC_CLR_TX_ABRT); return -1; }
        if (rv_time() > until) return -1;
    }
    return (int)(rv_mmio_read(i2c + IC_DATA_CMD) & 0xff);
}

static int pmic_write(int reg, int v)
{
    rv_mmio_write(i2c + IC_DATA_CMD, (unsigned int)reg);
    rv_mmio_write(i2c + IC_DATA_CMD, (unsigned int)(v & 0xff) | CMD_STOP);
    if (i2c_wait(ST_TFE, 1, 10000) < 0) return -1;
    return i2c_wait(ST_ACTIVITY, 0, 10000);
}

static long sel_mv(int sel)
{
    sel &= 0x7f;
    return sel <= 70 ? 500 + 10L * sel : 1220 + 20L * (sel - 71);
}

/* does bootargs hold the word w (a whole word) */
static int has_arg(const char *args, const char *w)
{
    long n = kstrlen((char *)w);
    for (const char *p = args; p && *p; p++)
        if (p == args || p[-1] == ' ') {
            long i = 0;
            while (i < n && p[i] == w[i]) i++;
            if (i == n && (p[n] == 0 || p[n] == ' ')) return 1;
        }
    return 0;
}

static long syscon(void)
{
    long base = rv_fdt_reg("starfive,jh7110-sys-syscon", 0, 0);
    if (!base && rv_fdt_reg("starfive,jh7110-clkgen", 0, 0)) base = 0x13030000;
    return base ? rv_io_va(base) : 0;
}

/* at boot, before the modules: report the CPU rail and clock and raise
 * them to 1.5 GHz, unless bootargs say cpumhz=1000 */
void rv_cpu_clock_start(const char *bootargs)
{
    if (!rv_board || !rv_hw.jh7110 || !rv_hw.syscrg || !rv_hw.pmic_i2c) return;
    long crg = rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg), sc = syscon();
    if (!crg || !sc) return;
    long pll = rv_jh7110_pll_rate(0) / 1000000;
    int sel = i2c_up(crg) < 0 ? -1 : pmic_read(AXP_DCDC2);
    if (sel < 0) {
        kprintf("pmic: no answer on I2C5; cpu PLL0 %ld MHz\n", pll);
        return;
    }
    kprintf("pmic: cpu rail %ld mV, PLL0 %ld MHz\n", sel_mv(sel), pll);
    if (has_arg(bootargs, "cpumhz=1000") || pll == 1500) return;
    if ((sel & 0x7f) < SEL_1040MV) {
        if (pmic_write(AXP_DCDC2, (sel & 0x80) | SEL_1040MV) < 0) { kprintf("pmic: cannot set the cpu rail\n"); return; }
        delay_us(5000);                 /* the rail's ramp, with room */
        int now = pmic_read(AXP_DCDC2);
        if (now < 0 || (now & 0x7f) != SEL_1040MV) { kprintf("pmic: the cpu rail reads %d after the write: staying at %ld MHz\n", now, pll); return; }
        kprintf("pmic: cpu rail %ld mV\n", sel_mv(now));
    }
    unsigned int root = rv_mmio_read(crg + CPU_ROOT);
    rv_mmio_write(crg + CPU_ROOT, root & ~(1U << 24));                /* the CPU from the oscillator */
    delay_us(10);
    rv_mmio_write(sc + PLL0_PD, rv_mmio_read(sc + PLL0_PD) | 3U << 24);   /* integer mode */
    rv_mmio_write(sc + PLL0_PREDIV, (rv_mmio_read(sc + PLL0_PREDIV) & ~0x3fU) | 2);
    rv_mmio_write(sc + PLL0_FBDIV, (rv_mmio_read(sc + PLL0_FBDIV) & ~0xfffU) | 125);
    rv_mmio_write(sc + PLL0_FRAC, rv_mmio_read(sc + PLL0_FRAC) & ~(3U << 28));
    delay_us(1000);                     /* PLL0 settles */
    rv_mmio_write(crg + CPU_ROOT, root | 1U << 24);                   /* the CPU from PLL0 again */
    delay_us(10);
    kprintf("pmic: PLL0 %ld MHz\n", rv_jh7110_pll_rate(0) / 1000000);
}
#endif
