#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "power.h"

enum { CRG = 0x1000, WDT = 0x2000, GPIO = 0x4000 };
enum { PROBE, ARM_GRACE, ARM_NOW, WARM, COLD, SHUTDOWN, I2C_READY, I2C_STUCK, FAILED, EXPIRED };
static int events[16], nevents, srst, hang_cold, reset_stuck, unlocked, clears;
static int pmic, i2c_stuck, powered_off;
static unsigned int i2c_gate, i2c_reset;
static unsigned int gates[2], resets, control, count, doen, dout;
static int gpio_writes;
static jmp_buf reset;

static void event(int what)
{
    assert(nevents < (int)(sizeof events / sizeof events[0]));
    events[nevents++] = what;
}

static void expect(const int *wanted, int n)
{
    assert(nevents == n);
    assert(!memcmp(events, wanted, n * sizeof events[0]));
}

#define EXPECT(...) expect((int[]){__VA_ARGS__}, sizeof((int[]){__VA_ARGS__}) / sizeof(int))

static void prepare(int has_srst)
{
    srst = has_srst;
    nevents = hang_cold = reset_stuck = unlocked = clears = 0;
    pmic = i2c_stuck = powered_off = 0;
    i2c_gate = 0x1234;
    i2c_reset = 0xffffffff;
    gates[0] = 0x18;
    gates[1] = 0x23;
    resets = 0xffffffff;
    control = count = 0;
}

unsigned int rv_mmio_read(long addr)
{
    switch (addr) {
    case CRG + 0x23c: return i2c_gate;
    case CRG + 0x300: return i2c_reset;
    case CRG + 0x310:
        if (i2c_stuck) return 0;
        assert(i2c_gate == 0x80001234 && i2c_reset == 0xfffdffff);
        event(I2C_READY);
        return ~i2c_reset;
    case CRG + 0x1e8: return gates[0];
    case CRG + 0x1ec: return gates[1];
    case CRG + 0x304: return resets;
    case CRG + 0x314: return reset_stuck ? 0 : ~resets;
    case GPIO: return doen;
    case GPIO + 4: return dout;
    default: assert(0); return 0;
    }
}

void rv_mmio_write(long addr, unsigned int value)
{
    switch (addr) {
    case CRG + 0x23c: assert(pmic && value == 0x80001234); i2c_gate = value; return;
    case CRG + 0x300:
        assert(i2c_gate == 0x80001234 && value == 0xfffdffff);
        i2c_reset = value;
        return;
    case CRG + 0x1e8: assert(value == 0x80000018); gates[0] = value; return;
    case CRG + 0x1ec: assert(value == 0x80000023); gates[1] = value; return;
    case CRG + 0x304: assert(value == 0xffff9fff); resets = value; return;
    case GPIO:
        assert(gpio_writes == 1);   /* select the output level first */
        gpio_writes++;
        doen = value;
        return;
    case GPIO + 4: gpio_writes++; dout = value; return;
    }
    assert(gates[0] >> 31 && gates[1] >> 31 && !(resets & 0x6000));
    if (addr == WDT + 0xc00) {
        assert(value == (unlocked ? ~0x1acce551U : 0x1acce551U));
        unlocked = !unlocked;
        return;
    }
    assert(unlocked);
    switch (addr) {
    case WDT + 8:
        assert(value == 0 || (value == 3 && count && clears));
        control = value;
        if (value == 3) event(count == 1 ? ARM_NOW : ARM_GRACE);
        break;
    case WDT + 0xc: assert(!control && value == 1); clears++; break;
    case WDT: assert(!control && clears && (value == 1 || value == 12000000)); count = value; break;
    default: assert(0);
    }
}

long rv_sbi_base(long fid, long ext)
{
    assert(fid == 3 && ext == 0x53525354);
    event(PROBE);
    return srst;
}

long rv_sbi(long ext, long fid, long type, long reason, long a2, long a3)
{
    assert(srst > 0 && ext == 0x53525354 && !fid && !a2 && !a3);
    if (type == 2) { assert(!reason); event(WARM); }
    if (type == 1) { assert(!reason); event(COLD); }
    if (type == 0) {
        assert(reason == 1);
        event(SHUTDOWN);
        if (powered_off) longjmp(reset, 1);
    }
    if (type == 1 && hang_cold) {
        /* Model the watchdog reset after two intervals without
         * returning from this ECALL. */
        assert(!unlocked && control == 3 && count == 12000000);
        event(EXPIRED);
        longjmp(reset, 1);
    }
    return -2;
}

void rv_power_console(const char *msg)
{
    if (strstr(msg, "I2C5 reset did not release")) {
        event(I2C_STUCK);
        return;
    }
    assert(strstr(msg, "watchdog is unavailable") ||
           (strstr(msg, "could not power off") && strstr(msg, "You can unplug")));
    event(FAILED);
}

static void reset_tests(void)
{
    prepare(1);
    pmic = 1;
    rv_system_reset(254, 1, WDT, CRG, pmic);
    EXPECT(PROBE, I2C_READY, ARM_GRACE, WARM, COLD, ARM_NOW);

    prepare(1);
    hang_cold = 1;
    if (!setjmp(reset)) {
        rv_system_reset(254, 1, WDT, CRG, pmic);
        assert(0);
    }
    EXPECT(PROBE, ARM_GRACE, WARM, COLD, EXPIRED);

    prepare(0);
    rv_system_reset(254, 1, WDT, CRG, pmic);
    EXPECT(PROBE, ARM_NOW);

    prepare(1);
    reset_stuck = 1;
    rv_system_reset(254, 1, WDT, CRG, pmic);
    EXPECT(PROBE, WARM, COLD, FAILED);

    prepare(1);
    pmic = powered_off = 1;
    if (!setjmp(reset)) {
        rv_system_reset(7, 1, WDT, CRG, pmic);
        assert(0);
    }
    EXPECT(PROBE, I2C_READY, SHUTDOWN);
    assert(!control);

    prepare(1);
    pmic = i2c_stuck = 1;
    rv_system_reset(7, 1, WDT, CRG, pmic);
    EXPECT(PROBE, I2C_STUCK, SHUTDOWN, FAILED);
    assert(!control);

    prepare(0);
    pmic = 1;
    rv_system_reset(7, 1, WDT, CRG, pmic);
    EXPECT(PROBE, FAILED);
    assert(i2c_gate == 0x1234 && i2c_reset == 0xffffffff);

    prepare(1);
    rv_system_reset(254, 0, 0, 0, 0);
    EXPECT(PROBE, COLD, FAILED);
    puts("ok   rv64power: SRST probe, warm/cold order, non-returning firmware, watchdog, I2C5 clock/reset and power-off");
}

static void heartbeat_tests(void)
{
    /* An active-low LED on pin 2 demonstrates that the pin is selectable.
     * The other pins and the reserved bits in pin 2's fields stay intact. */
    doen = 0x8a978fed;
    dout = 0x46fa1293;
    gpio_writes = 0;
    rv_heartbeat_output(GPIO, 2, 1, 0);
    assert(doen == 0x8a908fed && dout == 0x46f11293 && gpio_writes == 2);

    rv_heartbeat_restart();
    for (int ms = 0; ms < 1260; ms += 10) {
        int on = ms < 70 || (ms >= 310 && ms < 380);
        /* Load changes mid-pattern take effect on the next pair. */
        int level = rv_heartbeat_level(ms, ms ? 1000 : 0);
        assert(level == on);
        rv_heartbeat_output(GPIO, 2, 1, level);
        assert(dout == (on ? 0x46f01293 : 0x46f11293));
    }

    for (int ms = 0; ms < 860; ms += 10)
        assert(rv_heartbeat_level(1260 + ms, 1000) == (ms < 70 || (ms >= 210 && ms < 280)));
    assert(rv_heartbeat_level(2120, 1000));
    rv_heartbeat_restart();
    assert(rv_heartbeat_level(2300, 5000));
    assert(!rv_heartbeat_level(2370, 5000));
    assert(rv_heartbeat_level(2420, 5000));
    puts("ok   rv64power: heartbeat pulses at loads 0, 1 and 5, restart and GPIO polarity");
}

int main(void)
{
    reset_tests();
    heartbeat_tests();
    return 0;
}
