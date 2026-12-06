/* Restore the gates and MAC reset that U-Boot can turn off after DHCP.
 * The PHY delays, pinmux, syscon mode and clock parents stay as set by
 * firmware. The IDs below are register indices within each CRG bank. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"

#define CLK_ENABLE (1U << 31)
#define AON_GMAC0_AHB 2
#define AON_GMAC0_AXI 3
#define AON_GMAC0_TX 5
#define SYS_GMAC0_GTXCLK 108
#define SYS_GMAC0_PTP 109
#define SYS_GMAC0_GTXC 111
#define SYS_GMAC1_AHB 97
#define SYS_GMAC1_AXI 98
#define SYS_GMAC1_TX 105
#define SYS_GMAC1_PTP 102
#define SYS_GMAC1_GTXCLK 100
#define SYS_GMAC1_GTXC 107

static void clock_on(long base, int id)
{
    long addr = base + id * 4;
    rv_mmio_write(addr, rv_mmio_read(addr) | CLK_ENABLE);
}

int rv_gmac_clocks(void)
{
    if (!rv_hw.syscrg || (rv_hw.gmac_port == 0 && !rv_hw.aoncrg)) return -1;
    long sys = rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg), reset, status;
    unsigned int mask;
    if (rv_hw.gmac_port == 0) {
        long aon = rv_device_va(RV_AON_CRG_SLOT, rv_hw.aoncrg);
        clock_on(sys, SYS_GMAC0_GTXCLK);
        clock_on(sys, SYS_GMAC0_PTP);
        clock_on(sys, SYS_GMAC0_GTXC);
        clock_on(aon, AON_GMAC0_AHB);
        clock_on(aon, AON_GMAC0_AXI);
        clock_on(aon, AON_GMAC0_TX);
        reset = aon + 0x38;
        status = aon + 0x3c;
        mask = 3;                    /* AON reset indices 0 and 1 */
    } else {
        clock_on(sys, SYS_GMAC1_GTXCLK);
        clock_on(sys, SYS_GMAC1_PTP);
        clock_on(sys, SYS_GMAC1_GTXC);
        clock_on(sys, SYS_GMAC1_AHB);
        clock_on(sys, SYS_GMAC1_AXI);
        clock_on(sys, SYS_GMAC1_TX);
        reset = sys + 0x300;
        status = sys + 0x310;
        mask = 12;                   /* SYS reset indices 66 and 67 */
    }
    rv_mmio_write(reset, rv_mmio_read(reset) & ~mask);
    long end = arch_clock_ms() + 10;
    do {
        if ((rv_mmio_read(status) & mask) == mask) return 0;
    } while (arch_clock_ms() < end);
    return -1;
}
#endif
