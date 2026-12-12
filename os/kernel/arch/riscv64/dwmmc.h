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
    int high_speed;                 /* the board allows SD high speed (50 MHz): try CMD6 */
    int hs, slowed;                 /* in high speed now; it was given up after a failed transfer */
    int hs_card;                    /* the card switched to high speed (CMD6): 50 MHz with the IDMAC */
    const char *slow_fail;          /* that failure, for the kernel log */
    unsigned int slow_events, slow_status, slow_idsts;
    int slow_done, slow_words, slow_sectors, slow_write;
    unsigned long sectors;
    unsigned int rca;
    int high_capacity, fifo;
    unsigned int single_only;       /* one bit per transfer direction */
    /* Optional: pause with interrupts off until an IRQ or timer tick.
     * The argument is INTMASK, zero for status-only waits. */
    void (*pause)(unsigned int events);
    /* Optional: the internal DMA (IDMAC). With dma_buf set, a transfer
     * of at most dma_max bytes goes through that buffer (physically
     * contiguous, whole cache lines) with descriptors in desc (a page:
     * 128 of the 64-bit kind), if HCON says the controller has an IDMAC.
     * dma_sync(pa, len) makes memory and the device agree (both ways).
     * Set after dw_mmc_init; zero leaves the FIFO path (PIO). */
    unsigned char *dma_buf;
    unsigned int *desc;
    unsigned long dma_pa, desc_pa;
    int dma_max;
    void (*dma_sync)(unsigned long pa, long len);
    int dma_ready, dma64;           /* set up; descriptors with 64-bit addresses */
    /* the first failure of the last transfer, for the kernel log */
    const char *fail;
    unsigned int fail_events, fail_status, fail_idsts;
    int fail_done, fail_words;
};

int dw_mmc_dma_start(struct dw_mmc *host);   /* 1: the IDMAC is used; 0: PIO stays */

int dw_mmc_init(struct dw_mmc *host);
int dw_mmc_transfer(struct dw_mmc *host, unsigned long lba, void *buf, int sectors, int write);
int dw_mmc_irq(struct dw_mmc *host);
int dw_mmc_flush(struct dw_mmc *host);
int dw_mmc_partition(struct dw_mmc *host, int part, unsigned long *first, unsigned long *count);

#endif
