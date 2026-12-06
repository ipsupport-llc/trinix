/* DesignWare MSHC. Time is monotonic milliseconds. All disk
 * addresses here are 512-byte sectors, irrespective of TFS block size. */
#ifndef RV_DWMMC_H
#define RV_DWMMC_H

#define SD_SECTOR_SIZE 512

struct dw_mmc {
    unsigned int (*read)(int reg);
    void (*write)(int reg, unsigned int value);
    long (*ms)(void);
    long clock_hz;
    int fifo_depth, wide;
    unsigned long sectors;
    unsigned int rca;
    int high_capacity, fifo;
    unsigned int single_only;       /* one bit per transfer direction */
    /* Optional: pause with interrupts off until an IRQ or timer tick.
     * The argument is INTMASK, zero for status-only waits. */
    void (*pause)(unsigned int events);
    /* the first failure of the last transfer, for the kernel log */
    const char *fail;
    unsigned int fail_events, fail_status;
    int fail_done, fail_words;
};

int dw_mmc_init(struct dw_mmc *host);
int dw_mmc_transfer(struct dw_mmc *host, unsigned long lba, void *buf, int sectors, int write);
int dw_mmc_irq(struct dw_mmc *host);
int dw_mmc_flush(struct dw_mmc *host);
int dw_mmc_partition(struct dw_mmc *host, int part, unsigned long *first, unsigned long *count);

#endif
