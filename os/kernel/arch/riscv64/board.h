/* The standard SBI/FDT boot path. Addresses from the tree are physical. */
#ifndef RV_BOARD_H
#define RV_BOARD_H

#define RV_GIGAPAGE (1L << 30)
#define RV_MEGAPAGE (1L << 21)
#define RV_IO_VA    (128L * RV_GIGAPAGE)
#define RV_PLIC_VA  (RV_IO_VA + RV_MEGAPAGE)
#define RV_TRNG_SLOT 3
#define RV_STG_SLOT 4
#define RV_MMC_SLOT 5
#define RV_WDT_SLOT 6
#define RV_SYSCRG_SLOT 7
#define RV_AON_GPIO_SLOT 8
#define RV_CCACHE_SLOT 9
#define RV_PCIE_APB_SLOT 12
#define RV_PCIE_STG_SLOT 13
#define RV_PCIE_STGCON_SLOT 14
#define RV_PCIE_SYSCRG_SLOT 15
#define RV_PCIE_SYSCON_SLOT 16
#define RV_PCIE_GPIO_SLOT 17
#define RV_PCIE_PHY_SLOT 18
#define RV_DYN_SLOT 19                /* 19..31: rv_io_va, mapped on first use */
#define RV_DYN_END 32
#define RV_PCI_ECAM_SLOT 32           /* 128 entries: all 256 MiB of ECAM */
#define RV_PCI_MMIO_SLOT 160          /* 32 entries for assigned memory BARs */
#define RV_PCI_MMIO_NSLOT 32

struct rv_cpu_info {
    const char *model, *isa_base, *isa, *extensions;
    long extensions_len;
};

struct rv_board_info {
    long ram, memsz, initrd, initrd_end, timebase;
    long hart[NCPU];
    struct rv_cpu_info cpu[NCPU];
    int sstc[NCPU], nharts;
    long uart, uart_clock;
    int uart_width, uart_shift, uart_irq;
    long plic;
    int plic_context, plic_sources;     /* plic_context: hart 0's S-mode context, -1: no PLIC */
    int plic_ctx[NCPU];                 /* each logical hart's S-mode context, -1: none */
    long trng, trng_crg;
    long crypto, crypto_crg, sdma;      /* the crypto engine, its STG clocks and its PL080 (crypto(4)) */
    int sdma_tx, sdma_rx;               /* the PL080 request lines: to the engine, from it */
    long wdt, syscrg, heartbeat_gpio;
    int jh7110, pmic_i2c, heartbeat_pin, heartbeat_active_low;
    long mmc, mmc_clock;
    int mmc_fifo, mmc_wide, mmc_irq;
    int mmc_hs;                        /* cap-sd-highspeed: SD high speed (50 MHz) allowed */
    long mmc_irq_parent;
    long ccache, aoncrg;
    long sysgpio;                      /* the JH7110's SYS GPIO block (jhgpio.c, /dev/gpio) */
    /* a SYSCRG device with its pins: /dev/i2c0 (the header), /dev/i2c5
     * (the board's PMIC, EEPROM), /dev/pwm, /dev/spi0 */
    struct rv_pinned {
        long base;                     /* 0: not there */
        int clk, rst;                  /* SYSCRG's clock and reset */
        int npins;                     /* the pinmux cells of its pinctrl-0, applied when it opens, */
        unsigned int pins[8], pad_set[8], pad_clear[8];   /* each with its pad's settings */
    } i2c[2], pwm, spi0;
    struct rv_gmac {                    /* the Ethernet ports, by port number (0, 1); base 0: none */
        long base, irq_parent;
        int phy, irq, rmii;             /* PHY address (-1: look for one), PLIC source, RMII (else RGMII) */
        long rx_delay_ps, tx_delay_ps;  /* the PHY's RGMII delays (rgmii-id), -1: none given */
        unsigned char mac[6];
    } gmac[2];
    /* A PCI host: pc, the one the USB stack and the display use (QEMU
     * virt's ECAM host, the JH7110's pcie0), and on the JH7110 pc1, pcie1
     * (the VisionFive 2's M.2 slot: NVMe). fdt.c fills both. */
    struct rv_pcie_hw {
    /* PCI INTx: the host's interrupt-map (ECAM hosts: QEMU virt) or the
     * host's own interrupt with INTx behind it (the JH7110's PLDA) */
    const unsigned char *pci_intmap;
    long pci_intmap_len;
    unsigned int pci_intmap_mask[4];
    int pci_irq;
    long pci_ecam, pci_ecam_size;
    long pci_mem32, pci_mem32_size;
    long pci_mem64, pci_mem64_size;
    long pci_mem32_pci, pci_mem64_pci;
    long pcie_cfg, pcie_cfg_size, pcie_apb;
    long pcie_stgcrg, pcie_stgcon, pcie_syscrg;
    long pcie_syscon, pcie_gpio, pcie_phy;
    int pcie_domain, pcie_noc_clock;
    unsigned int pcie_stgclks, pcie_stgresets;
    int pcie_ar, pcie_aw, pcie_rp_nep, pcie_lnksta;
    int pcie_perst, pcie_perst_low, pcie_power, pcie_power_low;
    int pcie_phy_mode, pcie_phy_usb, pcie_phy_connect;
    } pc, pc1;
    unsigned char *rng_seed, *kaslr_seed;
    long rng_len, kaslr_len;
    const char *args;
};

extern struct rv_board_info rv_hw;
extern int rv_board_mapped;
int rv_fdt_read(const void *dtb, long hart, long image);
void rv_fdt_reserve(void);
long rv_board_irq_pending(void);
int rv_gmac_irq_enable(int port, int on);
int rv_sd_irq_enable(void);
void rv_sd_irq(void);
void rv_sd_timer(int on);
long rv_sbi(long ext, long fid, long a0, long a1, long a2, long a3);
long rv_sbi_base(long fid, long ext);
extern long rv_sbi_present;
void rv_io_fence(void);
long rv_cycle_count(void);
long rv_sd_root(const char *args);
const char *rv_root_name(void);
int rv_sd_card(void);             /* sdroot.c: the SD card is set up, root or not */   /* sdroot.c: root=NAME not on the SD path, else 0 */
long rv_sd_blocks(void);
long rv_sd_io(long op, long block, void *buf);
long rv_sd_iov(long op, long blk, long n, void **pages);   /* a run of root blocks in one request */
long rv_sd_iov_max(void);
long rv_sd_flush(void);
long rv_device_va(int slot, long addr);
long rv_io_map(int slot, long pa, long size);
unsigned int rv_mmio_read(long addr);
void rv_mmio_write(long addr, unsigned int value);
int rv_gmac_start(int port);              /* gmacclk.c: clocks, resets, interface mode */
int rv_gmac_speed(int port, int speed);   /* the transmit clock for a link speed */
int rv_usb_start(const char *args);
void rv_fb_start(const char *args);    /* fbcon.c: the HDMI text console */
void rv_thermal_tick(long now);        /* thermal.c: from hart 0's tick */
long rv_pci_bar(unsigned int id, int bar, long *size);   /* pci.c */
long rv_io_va(long pa);                /* pmap.c: any MMIO address, mapped on first use */

/* fdt.c, at run time: registers and named clocks, resets and power
 * domains of the first enabled node with a compatible string */
enum { RV_REF_OTHER, RV_REF_SYSCRG, RV_REF_AONCRG, RV_REF_STGCRG, RV_REF_VOUTCRG, RV_REF_PMU, RV_REF_FIXED };
struct rv_ref { long base, id; int kind; };
long rv_fdt_reg(const char *compatible, int index, long *size);
int rv_fdt_ref(const char *compatible, const char *list, const char *name, struct rv_ref *ref);
int rv_fdt_ref_at(long reg, const char *list, const char *name, struct rv_ref *ref);   /* of the node at reg */
int rv_fdt_syscon_at(long reg, const char *prop, long *base, long *offset, long *shift);

/* jh7110crg.c: clocks and resets of the JH7110 clock-and-reset units */
int rv_crg_clock(struct rv_ref *clk, int on);
int rv_crg_parent(struct rv_ref *clk, int parent);
int rv_crg_reset(struct rv_ref *rst, int assert);
int rv_pmu_on(struct rv_ref *domain);
int rv_crg_divider(struct rv_ref *clk, int div);
long rv_jh7110_pll_rate(int n);
int rv_usb_tick(void);
int rv_usb_cons_getc(void);
int rv_jh7110_pcie_start(void);
long rv_pci_init1(void);                 /* pci.c: pcie1 (the M.2 slot), once */
long rv_pci_class_bar(int d, unsigned int classcode, int bar, long *size);
long rv_pci_init(void);
long rv_pci_xhci(void);
int rv_pci_xhci_irq(void);              /* pci.c: the PLIC interrupt of the xHCI's INTx, -1 none */
void rv_pci_intx_ack(void);             /* pci.c: the host's INTx status, after the device's */
int rv_usb_irq(void);                   /* xhci.c: the controller's interrupt; 1: keyboard input */
int rv_pci_irq_enable(int irq);         /* board.c: unmask a PCI interrupt in the PLIC */
long rv_pci_mmio_map(long pa, long size);

#endif
