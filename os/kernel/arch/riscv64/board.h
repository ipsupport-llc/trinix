/* The standard SBI/FDT boot path. Addresses from the tree are physical. */
#ifndef RV_BOARD_H
#define RV_BOARD_H

#define RV_GIGAPAGE (1L << 30)
#define RV_MEGAPAGE (1L << 21)
#define RV_IO_VA    (128L * RV_GIGAPAGE)
#define RV_PLIC_VA  (RV_IO_VA + RV_MEGAPAGE)

struct rv_board_info {
    long ram, memsz, initrd, initrd_end, timebase;
    long hart[NCPU];
    int sstc[NCPU], nharts;
    long uart, uart_clock;
    int uart_width, uart_shift, uart_irq;
    long plic;
    int plic_context, plic_sources;
    const char *args;
};

extern struct rv_board_info rv_hw;
extern int rv_board_mapped;
int rv_fdt_read(const void *dtb, long hart, long image);
void rv_fdt_reserve(void);
long rv_board_irq_pending(void);
long rv_sbi(long ext, long fid, long a0, long a1, long a2, long a3);
long rv_sbi_base(long fid, long ext);
extern long rv_sbi_present;
void rv_io_fence(void);

#endif
