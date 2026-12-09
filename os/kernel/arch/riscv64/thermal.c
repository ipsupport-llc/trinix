/* thermal.c - the JH7110's temperature sensor and the CPU clock it
 * guards (hw.temperature, hw.cpu_mhz, hw.throttle; docs/BOARDS.md).
 *
 * The sensor (compatible "starfive,jh7110-temp", its "sense" and "bus"
 * clocks and resets in the device tree) has one register: bit 1 powers
 * the analog core down, bit 0 is its reset (0: held), bit 2 runs the
 * conversions, bits 27..16 hold the last value v, which is
 * v * 237.5 / 4094 - 81.1 degrees Celsius. Powered up (50 us after
 * bit 1 clears, then out of reset) it converts on its own.
 *
 * Hart 0's tick reads it every 250 ms. At or above hw.temp_passive the
 * CPU core clock's divider doubles, once a second, up to four times
 * the divider found at boot; 2 degrees below the trip it halves again,
 * once every 5 s. A lower clock at the same voltage is always safe. At
 * hw.temp_critical init is asked to power off, as the power button
 * does. The trip points are the JH7110 device tree's (85 and 100). */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"

#define TEMP_COMPAT "starfive,jh7110-temp"
#define TEMP_RSTN (1U << 0)
#define TEMP_PD (1U << 1)
#define TEMP_RUN (1U << 2)
#define TEMP_DOUT(v) ((v) >> 16 & 0xfff)

#define CPU_ROOT 0                      /* SYSCRG: bit 24 selects PLL0 (else the 24 MHz oscillator) */
#define CPU_CORE 4                      /* SYSCRG: the core clock's divider in bits 23..0 */
#define CPU_CORE_DIV_MAX 7
#define OSC_HZ 24000000

#define POLL_MS 250
#define UP_MS 1000
#define DOWN_MS 5000
#define HYST 2000

static long sensor;                     /* the register's virtual address; 0: none */
static long crg;                        /* SYSCRG's */
static int base_div, step;              /* the divider at boot; doublings now */
static long polled, stepped;

static void delay_us(long us)
{
    long until = rv_time() + rv_hw.timebase / 1000000 * us + 1;
    while (rv_time() < until) ;
}

static int core_div(void)
{
    int d = (int)(rv_mmio_read(crg + CPU_CORE) & 0xffffff);
    return d ? d : 1;
}

static void cpu_mhz_update(void)
{
    long root = rv_mmio_read(crg + CPU_ROOT) >> 24 & 1 ? rv_jh7110_pll_rate(0) : OSC_HZ;
    hw_cpu_mhz = root > 0 ? root / core_div() / 1000000 : 0;
}

static void set_step(int s)
{
    int d = base_div << s;
    if (d > CPU_CORE_DIV_MAX) return;
    unsigned int v = rv_mmio_read(crg + CPU_CORE);
    rv_mmio_write(crg + CPU_CORE, (v & ~0xffffffU) | (unsigned int)d);
    step = s;
    hw_throttle = s;
    cpu_mhz_update();
}

static int sensor_ref(const char *list, const char *name, struct rv_ref *r)
{
    return rv_fdt_ref(TEMP_COMPAT, list, name, r);
}

/* the sensor and the CPU clock, at boot on a JH7110 */
void rv_thermal_start(void)
{
    if (!rv_board || !rv_hw.syscrg) return;
    crg = rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg);
    if (!crg) return;
    base_div = core_div();
    cpu_mhz_update();
    long pa = rv_fdt_reg(TEMP_COMPAT, 0, 0);
    struct rv_ref bus_clk, sense_clk, bus_rst, sense_rst;
    if (!pa || sensor_ref("clocks", "bus", &bus_clk) < 0 || sensor_ref("clocks", "sense", &sense_clk) < 0 ||
        sensor_ref("resets", "bus", &bus_rst) < 0 || sensor_ref("resets", "sense", &sense_rst) < 0) {
        kprintf("thermal: no temperature sensor in the device tree; cpu %ld MHz\n", hw_cpu_mhz);
        return;
    }
    long va = rv_io_va(pa);
    if (!va || rv_crg_clock(&bus_clk, 1) < 0 || rv_crg_reset(&bus_rst, 0) < 0 ||
        rv_crg_clock(&sense_clk, 1) < 0 || rv_crg_reset(&sense_rst, 0) < 0) {
        kprintf("thermal: the sensor's clocks or resets did not come up\n");
        return;
    }
    rv_mmio_write(va, TEMP_PD);         /* down first, then up with the reset held */
    delay_us(1);
    rv_mmio_write(va, 0);
    delay_us(100);
    rv_mmio_write(va, TEMP_RSTN);
    delay_us(1);
    rv_mmio_write(va, TEMP_RSTN | TEMP_RUN);
    delay_us(10000);                    /* the first conversion */
    sensor = va;
    hw_temperature = (long)TEMP_DOUT(rv_mmio_read(sensor)) * 237500 / 4094 - 81100;
    hw_thermal = 1;
    kprintf("thermal: %ld.%ld C, cpu %ld MHz\n", hw_temperature / 1000, hw_temperature % 1000 / 100, hw_cpu_mhz);
}

/* from hart 0's tick */
void rv_thermal_tick(long now)
{
    if (!sensor || now - polled < POLL_MS) return;
    polled = now;
    long t = (long)TEMP_DOUT(rv_mmio_read(sensor)) * 237500 / 4094 - 81100;
    hw_temperature = t;
    if (t >= hw_temp_critical) {
        static int asked;
        if (!asked) {
            asked = 1;
            kprintf("thermal: %ld C is critical (hw.temp_critical %ld): powering off\n", t / 1000, hw_temp_critical / 1000);
            poweroff_request();
        }
        return;
    }
    if (t >= hw_temp_passive && now - stepped >= UP_MS && (base_div << (step + 1)) <= CPU_CORE_DIV_MAX) {
        set_step(step + 1);
        stepped = now;
        kprintf("thermal: %ld C, cpu down to %ld MHz\n", t / 1000, hw_cpu_mhz);
    } else if (step > 0 && t < hw_temp_passive - HYST && now - stepped >= DOWN_MS) {
        set_step(step - 1);
        stepped = now;
        kprintf("thermal: %ld C, cpu back up to %ld MHz\n", t / 1000, hw_cpu_mhz);
    }
}
#endif
