/* SBI reset and the JH7110 watchdog and AON GPIO registers. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "power.h"

#define SBI_SRST 0x53525354L
#define SRST_SHUTDOWN 0
#define SRST_COLD 1
#define SRST_WARM 2

#define WDT_LOAD 0x000
#define WDT_CONTROL 0x008
#define WDT_INTCLR 0x00c
#define WDT_LOCK 0xc00
#define WDT_KEY 0x1acce551U
#define WDT_ENABLE 1
#define WDT_RESET_ENABLE 2

/* SYSCRG register indices. The watchdog core is gated from the 24 MHz
 * oscillator. The JH7110 needs two expirations to reset (erratum 1.3). */
#define WDT_APB_GATE (4 * 122)
#define WDT_CORE_GATE (4 * 123)
#define GATE_ENABLE (1U << 31)
#define WDT_RESETS (3U << 13)
#define WDT_GRACE_COUNT 12000000

static int reset_deassert(long crg, long bank, unsigned int bits)
{
    rv_mmio_write(crg + 0x2f8 + bank, rv_mmio_read(crg + 0x2f8 + bank) & ~bits);
    for (int i = 0; i < 1000; i++)
        if ((rv_mmio_read(crg + 0x308 + bank) & bits) == bits) return 1;
    return 0;
}

int rv_crg_on(long crg, int clk, int rst)
{
    long gate = crg + 4 * clk;
    rv_mmio_write(gate, rv_mmio_read(gate) | GATE_ENABLE);
    return reset_deassert(crg, 4 * (rst / 32), 1U << (rst % 32));
}

int rv_pmic_i2c_ready(long crg) { return rv_crg_on(crg, JH7110_I2C5_CLK, JH7110_I2C5_RST); }

static int watchdog_ready(long crg)
{
    rv_mmio_write(crg + WDT_APB_GATE, rv_mmio_read(crg + WDT_APB_GATE) | GATE_ENABLE);
    rv_mmio_write(crg + WDT_CORE_GATE, rv_mmio_read(crg + WDT_CORE_GATE) | GATE_ENABLE);
    return reset_deassert(crg, 4 * 3, WDT_RESETS);
}

static void watchdog_arm(long wdt, unsigned int count)
{
    rv_mmio_write(wdt + WDT_LOCK, WDT_KEY);
    rv_mmio_write(wdt + WDT_CONTROL, 0);
    rv_mmio_write(wdt + WDT_INTCLR, 1);
    rv_mmio_write(wdt + WDT_LOAD, count);
    rv_mmio_write(wdt + WDT_CONTROL, WDT_ENABLE | WDT_RESET_ENABLE);
    rv_mmio_write(wdt + WDT_LOCK, ~WDT_KEY);
}

/* The running watchdog (kernel.watchdog): a count of 60 s at 24 MHz.
 * The JH7110 resets on the second expiration, so a board whose timer
 * tick stops for some two minutes resets, and U-Boot's trial commands
 * then take Image.old if a new kernel was on trial (docs/BOARDS.md). */
#define WDT_RUN_COUNT 1440000000U

int rv_watchdog_start(long wdt, long crg)
{
    if (!watchdog_ready(crg)) return 0;
    watchdog_arm(wdt, WDT_RUN_COUNT);
    return 1;
}

/* a write to the interrupt clear register reloads the count */
void rv_watchdog_feed(long wdt)
{
    rv_mmio_write(wdt + WDT_LOCK, WDT_KEY);
    rv_mmio_write(wdt + WDT_INTCLR, 1);
    rv_mmio_write(wdt + WDT_LOCK, ~WDT_KEY);
}

void rv_watchdog_stop(long wdt)
{
    rv_mmio_write(wdt + WDT_LOCK, WDT_KEY);
    rv_mmio_write(wdt + WDT_CONTROL, 0);
    rv_mmio_write(wdt + WDT_INTCLR, 1);
    rv_mmio_write(wdt + WDT_LOCK, ~WDT_KEY);
}

/* A successful SRST call never returns. BASE probes the whole extension.
 * OpenSBI reports an unsupported reset type by returning from SRST. */
void rv_system_reset(long code, int jh7110, long wdt, long crg, int pmic_i2c)
{
    int srst = rv_sbi_base(3, SBI_SRST) > 0;
    if (srst && crg && pmic_i2c && !rv_pmic_i2c_ready(crg))
        rv_power_console("trinix: I2C5 reset did not release.\n");
    if (code != 254) {
        /* a running watchdog would reset a board that stays halted
         * (its registers only with the clocks on and out of reset) */
        if (wdt && crg && watchdog_ready(crg)) rv_watchdog_stop(wdt);
        if (srst) rv_sbi(SBI_SRST, 0, SRST_SHUTDOWN, code != 0, 0, 0);
        rv_power_console("trinix: firmware could not power off. You can unplug the board.\n");
        return;
    }

    /* Arm before ECALL so a firmware hang cannot prevent the fallback.
     * Give SRST about a second. If the calls return, expire immediately. */
    int armed = wdt && crg && watchdog_ready(crg);
    if (armed) watchdog_arm(wdt, srst ? WDT_GRACE_COUNT : 1);
    if (srst) {
        if (jh7110) rv_sbi(SBI_SRST, 0, SRST_WARM, 0, 0, 0);
        rv_sbi(SBI_SRST, 0, SRST_COLD, 0, 0, 0);
        if (armed) watchdog_arm(wdt, 1);
    }
    if (!armed) rv_power_console("trinix: reboot failed because the watchdog is unavailable.\n");
}

#define GPIO_DOEN 0
#define GPIO_DOUT 4
#define GPIO_DOEN_MASK 7U
#define GPIO_DOUT_MASK 15U

void rv_heartbeat_output(long gpio, int pin, int active_low, int on)
{
    int shift = 8 * pin;
    unsigned int out = rv_mmio_read(gpio + GPIO_DOUT);
    unsigned int val = (out & ~(GPIO_DOUT_MASK << shift)) | ((unsigned int)(on ^ active_low) << shift);
    if (out != val) rv_mmio_write(gpio + GPIO_DOUT, val);
    /* DOEN selector zero enables the output. Set the level before
     * enabling the driver and preserve the other pins and pad settings. */
    unsigned int en = rv_mmio_read(gpio + GPIO_DOEN);
    if (en & (GPIO_DOEN_MASK << shift))
        rv_mmio_write(gpio + GPIO_DOEN, en & ~(GPIO_DOEN_MASK << shift));
}

static long start, period;

void rv_heartbeat_restart(void) { period = 0; }

/* Linux's curve: 300 + 6720 / (7 + 5 * load). The kernel's one-minute
 * load is in thousandths. Round up to timer ticks, like the LED trigger. */
int rv_heartbeat_level(long now, long load)
{
    long tick = now / TICK_MS;
    if (!period || tick - start >= period) {
        start = tick;
        long ms = 300 + 6720000 / (7000 + 5 * load);
        period = (ms + TICK_MS - 1) / TICK_MS;
    }
    long offset = tick - start, second = period / 4;
    return offset < 70 / TICK_MS || (offset >= second && offset < second + 70 / TICK_MS);
}
#endif
