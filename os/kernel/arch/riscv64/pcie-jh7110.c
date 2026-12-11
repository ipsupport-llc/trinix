/* JH7110's PLDA XpressRICH3 PCIe root complex, as wired on the
 * VisionFive 2: PCIe0 is the VL805's upstream port. The register
 * sequence follows the hardware binding: PHY mux and PLL tuning, STG
 * clock/reset, root-port mode, outbound translation, PERST#, then LTSSM. */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "board.h"

#define CLK_ENABLE (1U << 31)
#define STG_RESET_ASSERT 0x74
#define STG_RESET_STATUS 0x78
#define SYSCLK_NOC_STG_AXI 96
#define STGCLK_PCIE_SLV_MAIN 14

/* STG syscon bit fields, at the offsets supplied by the FDT. */
#define STG_AR_MASK 0x007fff00U
#define STG_AR_PHY(n) ((unsigned int)(n) << (9 + 8))
#define STG_AW_MASK 0x00007fffU
#define STG_AW_PHY(n) ((unsigned int)(n) << 9)
#define STG_CLKREQ (1U << 22)
#define STG_CKREF_MASK (3U << 18)
#define STG_CKREF_EXTERNAL (2U << 18)
#define STG_RP_NEP (1U << 8)
#define STG_DATA_LINK (1U << 5)

/* PLDA bridge registers. */
#define PLDA_GEN_SETTINGS 0x80
#define PLDA_RP_ENABLE 1U
#define PLDA_PCI_IDS_DW1 0x9c
#define PLDA_PCI_MISC 0xb4
#define PLDA_FUNCTION_DIS (1U << 15)
#define PLDA_PCIE_WINROM 0xfc
#define PLDA_PREF_WIN64 (1U << 3)
#define PLDA_PMSG_SUPPORT_RX 0x3f0
#define PLDA_PMSG_LTR (1U << 2)
#define PLDA_CONFIG_SPACE 0x1000
#define PLDA_PCI_BAR0 0x10
#define PLDA_ATR_PCIE_WIN0 0x600
#define PLDA_ATR_SLV0 0x800
#define PLDA_ATR_ENTRY 0x20
#define PLDA_ATR_ENABLE 1U
#define PLDA_ATR_PARAM_CONFIG 1U
#define PLDA_ATR_PARAM_MEMORY 0U

/* JH7110 PCIe PHY and sysconmux fields. */
#define PHY_KVCO_LEVEL 0x28
#define PHY_PLL_CTL 0x7c
#define PHY_KVCO_TUNE 0x80
#define PHY_KVCO_LEVEL_VALUE 0x91U
#define PHY_KVCO_TUNE_VALUE 0x0cU
#define PHY_ENABLE_USB3 (1U << 4)
#define STG_PHY_MODE_MASK (3U << 20)
#define STG_PCIE_BUS_WIDTH_MASK (3U << 2)
#define STG_PCIE_BUS_WIDTH (1U << 3)
#define STG_PCIE_USB3_ENABLE (1U << 4)
#define SYS_USB_PDRSTN_SPLIT (1U << 17)

/* SYS GPIO: four pins a register, output-enable value zero enabled. */
#define GPIO_DOEN 0x00
#define GPIO_DOUT 0x40
#define GPIO_DOEN_MASK 0x3fU
#define GPIO_DOUT_MASK 0x7fU

static long apb, stgcrg, stgcon, syscrg, syscon, gpio, phy;

static unsigned int rd(long base, int off) { return rv_mmio_read(base + off); }
static void wr(long base, int off, unsigned int v) { rv_mmio_write(base + off, v); }

static void update(long base, int off, unsigned int mask, unsigned int value)
{
    wr(base, off, (rd(base, off) & ~mask) | (value & mask));
}

static void wait_ms(long ms)
{
    long end = arch_clock_ms() + ms;
    while (arch_clock_ms() < end) ;
}

/* pcie1's registers go through the dynamic slots (rv_io_va): the STG,
 * SYSCRG, syscon and GPIO blocks are pcie0's too, and rv_io_va finds
 * their mapping; a fixed slot would move pcie0's APB under it. */
static int map_controller(void)
{
    if (rv_hw.pc.pcie_domain != 0) {
        apb = rv_io_va(rv_hw.pc.pcie_apb);
        stgcrg = rv_io_va(rv_hw.pc.pcie_stgcrg);
        stgcon = rv_io_va(rv_hw.pc.pcie_stgcon);
        syscrg = rv_io_va(rv_hw.pc.pcie_syscrg);
        if (!apb || !stgcrg || !stgcon || !syscrg) return -ENOMEM;
        syscon = rv_hw.pc.pcie_syscon ? rv_io_va(rv_hw.pc.pcie_syscon) : 0;
        gpio = rv_hw.pc.pcie_gpio ? rv_io_va(rv_hw.pc.pcie_gpio) : 0;
        phy = rv_hw.pc.pcie_phy ? rv_io_va(rv_hw.pc.pcie_phy) : 0;
        return 0;
    }
    apb = rv_io_map(RV_PCIE_APB_SLOT, rv_hw.pc.pcie_apb, 0x1000);
    stgcrg = rv_io_map(RV_PCIE_STG_SLOT, rv_hw.pc.pcie_stgcrg, 0x1000);
    stgcon = rv_io_map(RV_PCIE_STGCON_SLOT, rv_hw.pc.pcie_stgcon, 0x1000);
    syscrg = rv_io_map(RV_PCIE_SYSCRG_SLOT, rv_hw.pc.pcie_syscrg, 0x318);
    if (!apb || !stgcrg || !stgcon || !syscrg) return -ENOMEM;
    syscon = rv_hw.pc.pcie_syscon ? rv_io_map(RV_PCIE_SYSCON_SLOT, rv_hw.pc.pcie_syscon, 0x1000) : 0;
    gpio = rv_hw.pc.pcie_gpio ? rv_io_map(RV_PCIE_GPIO_SLOT, rv_hw.pc.pcie_gpio, 0x1000) : 0;
    phy = rv_hw.pc.pcie_phy ? rv_io_map(RV_PCIE_PHY_SLOT, rv_hw.pc.pcie_phy, 0x1000) : 0;
    return 0;
}

/* GPIO26/28 (PERST#) and GPIO32/21 are ordinary GPIO function zero.
 * The function-select packing is regular in the pin decades these use. */
static void gpio_function0(int pin)
{
    int off, shift;
    if (pin >= 10 && pin < 20) {
        off = 0x29c;
        shift = pin == 10 ? 5 : 5 + 3 * (pin - 10);
    } else if (pin >= 20 && pin < 30) {
        off = 0x2a0;
        shift = 3 * (pin - 20);
    } else if (pin >= 30 && pin < 36) {
        off = 0x2a4;
        shift = 3 * (pin - 30);
    } else return;
    update(gpio, off, 3U << shift, 0);
}

static void gpio_output(int pin, int active_low, int logical)
{
    int physical = active_low ? !logical : logical;
    int off = 4 * (pin / 4), shift = 8 * (pin % 4);
    gpio_function0(pin);
    update(gpio, GPIO_DOUT + off, GPIO_DOUT_MASK << shift,
           (unsigned int)physical << shift);
    update(gpio, GPIO_DOEN + off, GPIO_DOEN_MASK << shift, 0);
}

static void setup_phy(void)
{
    if (!phy) {
        kprintf("pcie%d: no PHY node; keeping the firmware's PHY setup\n", rv_hw.pc.pcie_domain);
        return;
    }
    wr(phy, PHY_KVCO_LEVEL, PHY_KVCO_LEVEL_VALUE);
    wr(phy, PHY_KVCO_TUNE, PHY_KVCO_TUNE_VALUE);
    if (rv_hw.pc.pcie_phy_mode >= 0)
        update(stgcon, rv_hw.pc.pcie_phy_mode, STG_PHY_MODE_MASK, 0);
    if (rv_hw.pc.pcie_phy_usb >= 0) {
        update(stgcon, rv_hw.pc.pcie_phy_usb, STG_PCIE_BUS_WIDTH_MASK, STG_PCIE_BUS_WIDTH);
        update(stgcon, rv_hw.pc.pcie_phy_usb, STG_PCIE_USB3_ENABLE, 0);
    }
    if (syscon && rv_hw.pc.pcie_phy_connect >= 0)
        update(syscon, rv_hw.pc.pcie_phy_connect, SYS_USB_PDRSTN_SPLIT, 0);
    update(phy, PHY_PLL_CTL, PHY_ENABLE_USB3, 0);
    kprintf("pcie%d: PHY PCIe mode, pll ctl %x, kvco %x/%x\n", rv_hw.pc.pcie_domain,
            (int)rd(phy, PHY_PLL_CTL), (int)rd(phy, PHY_KVCO_LEVEL), (int)rd(phy, PHY_KVCO_TUNE));
}

static void clock_on(long base, int id)
{
    long addr = base + 4 * id;
    rv_mmio_write(addr, rv_mmio_read(addr) | CLK_ENABLE);
}

static int resets_out(unsigned int mask)
{
    /* The binding orders PCIe0/1 reset numbers from the AXI interfaces
     * through bridge and core to APB. Release them in that order. */
    for (int i = 0; i < 32; i++) {
        unsigned int bit = 1U << i;
        if (!(mask & bit)) continue;
        wr(stgcrg, STG_RESET_ASSERT, rd(stgcrg, STG_RESET_ASSERT) & ~bit);
        long end = arch_clock_ms() + 20;
        for (;;) {
            if (rd(stgcrg, STG_RESET_STATUS) & bit) break;
            if (arch_clock_ms() >= end) return -1;
        }
    }
    return 0;
}

static int clocks_resets(void)
{
    if (!rv_hw.pc.pcie_noc_clock) {
        kprintf("pcie%d: the FDT lacks the NOC STG AXI clock\n", rv_hw.pc.pcie_domain);
        return -ENODEV;
    }
    clock_on(syscrg, SYSCLK_NOC_STG_AXI);
    clock_on(stgcrg, STGCLK_PCIE_SLV_MAIN);
    for (int i = 8; i <= 13; i++)
        if (rv_hw.pc.pcie_stgclks & (1U << i)) clock_on(stgcrg, i);
    unsigned int need = rv_hw.pc.pcie_domain == 0 ? 0x0001f800U : 0x007e0000U;
    unsigned int have = rv_hw.pc.pcie_stgresets & need;
    if (have != need) {
        kprintf("pcie%d: incomplete reset list %x of %x\n", rv_hw.pc.pcie_domain,
                (int)have, (int)need);
        return -ENODEV;
    }
    if (resets_out(need) < 0) {
        kprintf("pcie%d: reset status stuck at %x\n", rv_hw.pc.pcie_domain,
                (int)rd(stgcrg, STG_RESET_STATUS));
        return -EIO;
    }
    kprintf("pcie%d: clocks noc/stg %x/%x, resets %x released\n", rv_hw.pc.pcie_domain,
            (int)rd(syscrg, 4 * SYSCLK_NOC_STG_AXI),
            (int)(rv_hw.pc.pcie_stgclks | (1U << STGCLK_PCIE_SLV_MAIN)),
            (int)rd(stgcrg, STG_RESET_STATUS));
    return 0;
}

static int ilog2_power(unsigned long v)
{
    if (!v || (v & (v - 1))) return -1;
    int n = 0;
    while (v >>= 1) n++;
    return n;
}

static int atr_window(int index, unsigned long src, unsigned long dst, unsigned long size, unsigned int param)
{
    int lg = ilog2_power(size);
    if (index < 0 || index >= 8 || lg < 12 || src % 4096 || dst % 4096) return -EINVAL;
    long base = apb + PLDA_ATR_SLV0 + index * PLDA_ATR_ENTRY;
    wr(base, 0x10, param);
    wr(base, 0x00, ((unsigned int)src & 0xfffff000U) |
       ((unsigned int)(lg - 1) << 1) | PLDA_ATR_ENABLE);
    wr(base, 0x04, (unsigned int)(src >> 32));
    wr(base, 0x08, (unsigned int)dst & 0xfffff000U);
    wr(base, 0x0c, (unsigned int)(dst >> 32));
    kprintf("pcie%d: ATR%d %lx -> %lx, %lx bytes, param %x\n", rv_hw.pc.pcie_domain,
            index, src, dst, size, (int)param);
    return 0;
}

static int setup_outbound(void)
{
    if (atr_window(0, (unsigned long)rv_hw.pc.pcie_cfg, 0,
                   (unsigned long)rv_hw.pc.pcie_cfg_size, PLDA_ATR_PARAM_CONFIG) < 0)
        return -EINVAL;
    int index = 1;
    if (rv_hw.pc.pci_mem32) {
        unsigned long pci = (unsigned long)(rv_hw.pc.pci_mem32_pci ? rv_hw.pc.pci_mem32_pci : rv_hw.pc.pci_mem32);
        if (atr_window(index++, (unsigned long)rv_hw.pc.pci_mem32, pci,
                       (unsigned long)rv_hw.pc.pci_mem32_size, PLDA_ATR_PARAM_MEMORY) < 0)
            return -EINVAL;
    }
    if (rv_hw.pc.pci_mem64) {
        unsigned long pci = (unsigned long)(rv_hw.pc.pci_mem64_pci ? rv_hw.pc.pci_mem64_pci : rv_hw.pc.pci_mem64);
        if (atr_window(index++, (unsigned long)rv_hw.pc.pci_mem64, pci,
                       (unsigned long)rv_hw.pc.pci_mem64_size, PLDA_ATR_PARAM_MEMORY) < 0)
            return -EINVAL;
    }
    return 0;
}

static void setup_bridge(void)
{
    update(stgcon, rv_hw.pc.pcie_rp_nep, STG_RP_NEP, STG_RP_NEP);
    update(stgcon, rv_hw.pc.pcie_aw, STG_CKREF_MASK, STG_CKREF_EXTERNAL);
    update(stgcon, rv_hw.pc.pcie_aw, STG_CLKREQ, STG_CLKREQ);
    kprintf("pcie%d: syscon ar %x aw %x rp_nep %x\n", rv_hw.pc.pcie_domain,
            (int)rd(stgcon, rv_hw.pc.pcie_ar), (int)rd(stgcon, rv_hw.pc.pcie_aw),
            (int)rd(stgcon, rv_hw.pc.pcie_rp_nep));

    /* Select physical functions 1..3 through the STG slave-level fields
     * and disable each in turn, then return the selectors to function 0. */
    for (int i = 1; i < 4; i++) {
        update(stgcon, rv_hw.pc.pcie_ar, STG_AR_MASK, STG_AR_PHY(i));
        update(stgcon, rv_hw.pc.pcie_aw, STG_AW_MASK, STG_AW_PHY(i));
        update(apb, PLDA_PCI_MISC, PLDA_FUNCTION_DIS, PLDA_FUNCTION_DIS);
    }
    update(stgcon, rv_hw.pc.pcie_ar, STG_AR_MASK, 0);
    update(stgcon, rv_hw.pc.pcie_aw, STG_AW_MASK, 0);

    update(apb, PLDA_GEN_SETTINGS, PLDA_RP_ENABLE, PLDA_RP_ENABLE);
    wr(apb, PLDA_CONFIG_SPACE + PLDA_PCI_BAR0, 0);
    wr(apb, PLDA_CONFIG_SPACE + PLDA_PCI_BAR0 + 4, 0);
    update(apb, PLDA_PCI_IDS_DW1, 0xffffff00U, 0x06040000U);
    update(apb, PLDA_PMSG_SUPPORT_RX, PLDA_PMSG_LTR, 0);
    update(apb, PLDA_PCIE_WINROM, PLDA_PREF_WIN64, PLDA_PREF_WIN64);
    kprintf("pcie%d: root port gen %x misc %x winrom %x pmsg %x\n", rv_hw.pc.pcie_domain,
            (int)rd(apb, PLDA_GEN_SETTINGS), (int)rd(apb, PLDA_PCI_MISC),
            (int)rd(apb, PLDA_PCIE_WINROM), (int)rd(apb, PLDA_PMSG_SUPPORT_RX));
}

static int wait_link(void)
{
    long start = arch_clock_ms();
    unsigned int v = rd(stgcon, rv_hw.pc.pcie_lnksta);
    for (int i = 0; i < 10; i++) {
        v = rd(stgcon, rv_hw.pc.pcie_lnksta);
        if (v & STG_DATA_LINK) {
            kprintf("pcie%d: link up after %ld ms, lnksta %x (ltssm bits %x)\n",
                    rv_hw.pc.pcie_domain, arch_clock_ms() - start, (int)v, (int)(v & 0x1f));
            return 0;
        }
        wait_ms(100);
    }
    kprintf("pcie%d: no link after %ld ms, lnksta %x (ltssm bits %x)\n",
            rv_hw.pc.pcie_domain, arch_clock_ms() - start, (int)v, (int)(v & 0x1f));
    return -ENODEV;
}

int rv_jh7110_pcie_start(void)
{
    if (!rv_hw.pc.pcie_cfg || !rv_hw.pc.pcie_apb || !rv_hw.pc.pcie_stgcrg ||
        !rv_hw.pc.pcie_stgcon || !rv_hw.pc.pcie_syscrg) return -ENODEV;
    if (map_controller() < 0) {
        kprintf("pcie%d: could not map the controller registers\n", rv_hw.pc.pcie_domain);
        return -ENOMEM;
    }
    kprintf("pcie%d: cfg %lx/%lx apb %lx, mem32 %lx/%lx mem64 %lx/%lx\n",
            rv_hw.pc.pcie_domain, rv_hw.pc.pcie_cfg, rv_hw.pc.pcie_cfg_size, rv_hw.pc.pcie_apb,
            rv_hw.pc.pci_mem32, rv_hw.pc.pci_mem32_size, rv_hw.pc.pci_mem64, rv_hw.pc.pci_mem64_size);
    setup_phy();
    if (clocks_resets() < 0) return -EIO;

    if (gpio && rv_hw.pc.pcie_power >= 0) {
        gpio_output(rv_hw.pc.pcie_power, rv_hw.pc.pcie_power_low, 1);
        kprintf("pcie%d: power GPIO%d on\n", rv_hw.pc.pcie_domain, rv_hw.pc.pcie_power);
    }
    if (gpio && rv_hw.pc.pcie_perst >= 0)
        gpio_output(rv_hw.pc.pcie_perst, rv_hw.pc.pcie_perst_low, 1);
    setup_bridge();
    if (setup_outbound() < 0) {
        kprintf("pcie%d: cannot program the outbound translation windows\n", rv_hw.pc.pcie_domain);
        return -EINVAL;
    }
    /* The inbound window: PCIe addresses 1:1 onto the AXI side, 2^38
     * bytes from 0 as Linux sets it (plda_pcie_setup_inbound_address_
     * translation). U-Boot leaves 2^30, below all of RAM: the drive's
     * DMA then missed the window, and missed the CPU's caches with it. */
    wr(apb, PLDA_ATR_PCIE_WIN0, rd(apb, PLDA_ATR_PCIE_WIN0) | 0x25U << 1);
    wr(apb, PLDA_ATR_PCIE_WIN0 + 4, 0);
    kprintf("pcie%d: inbound ATR srcparam %x srchi %x trsl %x/%x param %x\n",
            rv_hw.pc.pcie_domain, (int)rd(apb, PLDA_ATR_PCIE_WIN0),
            (int)rd(apb, PLDA_ATR_PCIE_WIN0 + 4), (int)rd(apb, PLDA_ATR_PCIE_WIN0 + 8),
            (int)rd(apb, PLDA_ATR_PCIE_WIN0 + 12), (int)rd(apb, PLDA_ATR_PCIE_WIN0 + 16));

    /* PERST# stays asserted for at least 100 ms. The downstream device
     * then gets another 100 ms before the first configuration request. */
    wait_ms(100);
    if (gpio && rv_hw.pc.pcie_perst >= 0) {
        gpio_output(rv_hw.pc.pcie_perst, rv_hw.pc.pcie_perst_low, 0);
        kprintf("pcie%d: PERST GPIO%d released\n", rv_hw.pc.pcie_domain, rv_hw.pc.pcie_perst);
    } else kprintf("pcie%d: no PERST GPIO; using the firmware's line state\n", rv_hw.pc.pcie_domain);
    wait_ms(100);
    return wait_link();
}

#endif
