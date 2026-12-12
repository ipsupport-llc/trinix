/* Exercise the SD interrupt path's sleep on QEMU virt with a RAM-backed
 * transfer held open until a second process has used the console: the
 * request's thread sleeps on its own kernel stack, the file system lock
 * keeps the peer's exit waiting, and the console call goes through. */
#define rv_sd_root unused_sd_root
#define rv_sd_irq_enable guest_sd_irq_enable
#define dw_mmc_transfer guest_sd_transfer
#define dw_mmc_flush guest_sd_flush
#include "../../../os/kernel/arch/riscv64/sdroot.c"
#undef rv_sd_root

static int pending, peer_ran, tested;

int guest_sd_irq_enable(void) { return 0; }
int guest_sd_flush(struct dw_mmc *h) { return 0; }

long rv_sd_root(const char *args)
{
    sd_irq_wanted = sd_flag_arg(args, "sdirq", 1);   /* the suite boots with sdirq=1 */
    blocks = (rv_hw.initrd_end - rv_hw.initrd) / BSIZE;
    return blocks;
}

/* the writer's child printed to the console (no file system lock needed)
 * and now waits in the lock's queue to exit: the writer holds the lock */
static int peer_done(void)
{
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).ppid == cur->pid && PROC_AT(i).state == P_SLEEPING && PROC_AT(i).chan == fs_lock_chan())
            return 1;
    return 0;
}

int guest_sd_transfer(struct dw_mmc *h, unsigned long lba, void *buf, int sectors, int write)
{
    char *p = buf;
    if (!tested && write && p[0] == 'S' && p[1] == 'D' && p[2] == 'I' && p[3] == 'O') {
        if (!h->pause) panic("SD guest: scheduler wait unavailable");
        pending = 1;
        kprintf("SD guest: write pending\n");
        long deadline = arch_clock_ms() + 15000;
        /* bounded by the clock alone: the child may sleep on the console's
         * output before it reaches the lock, and pause(0) then returns at
         * once, so a count of rounds ran out early on a loaded host */
        while (!peer_ran && arch_clock_ms() < deadline) {
            h->pause(0);
            peer_ran = peer_done();
        }
        if (!peer_ran) panic("SD guest: peer did not run during transfer");
        pending = 0;
        tested = 1;
        kprintf("SD guest: write resumed\n");
    }
    char *media = (char *)(rv_hw.initrd + lba * SD_SECTOR_SIZE);
    long n = sectors * SD_SECTOR_SIZE;
    if (write) kmemcpy(media, buf, n);
    else kmemcpy(buf, media, n);
    return 0;
}
