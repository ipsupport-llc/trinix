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
#define RV_GMAC_SLOT 10
#define RV_AON_CRG_SLOT 11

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
    int plic_context, plic_sources;
    long trng, trng_crg;
    long wdt, syscrg, heartbeat_gpio;
    int jh7110, pmic_i2c, heartbeat_pin, heartbeat_active_low;
    long mmc, mmc_clock;
    int mmc_fifo, mmc_wide, mmc_irq;
    long mmc_irq_parent;
    long ccache, gmac, aoncrg;
    int gmac_port, gmac_phy, gmac_irq;
    long gmac_irq_parent;
    unsigned char gmac_mac[6];
    unsigned char *rng_seed, *kaslr_seed;
    long rng_len, kaslr_len;
    const char *args;
};

extern struct rv_board_info rv_hw;
extern int rv_board_mapped;
int rv_fdt_read(const void *dtb, long hart, long image);
void rv_fdt_reserve(void);
long rv_board_irq_pending(void);
int rv_gmac_irq_enable(int on);
int rv_sd_irq_enable(void);
void rv_sd_irq(void);
void rv_sd_timer(int on);
long rv_sbi(long ext, long fid, long a0, long a1, long a2, long a3);
long rv_sbi_base(long fid, long ext);
extern long rv_sbi_present;
void rv_io_fence(void);
long rv_cycle_count(void);
long rv_sd_root(const char *args);
long rv_sd_blocks(void);
long rv_sd_io(long op, long block, void *buf);
long rv_sd_flush(void);
long rv_device_va(int slot, long addr);
unsigned int rv_mmio_read(long addr);
void rv_mmio_write(long addr, unsigned int value);
int rv_gmac_clocks(void);

#endif
