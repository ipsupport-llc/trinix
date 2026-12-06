/* Exercise the real SD continuation on QEMU virt with a RAM-backed
 * transfer held open until a second process can use the console. */
#define rv_sd_root unused_sd_root
#define rv_sd_irq_enable guest_sd_irq_enable
#define rv_sd_syscall_ok guest_sd_syscall_ok
#define dw_mmc_transfer guest_sd_transfer
#define dw_mmc_flush guest_sd_flush
#include "../../../os/kernel/arch/riscv64/sdroot.c"
#undef rv_sd_root
#undef rv_sd_syscall_ok

static int pending, peer_ran, tested;

int guest_sd_irq_enable(void) { return 0; }
int guest_sd_flush(struct dw_mmc *h) { return 0; }

long rv_sd_root(const char *args)
{
    sd_irq_wanted = sd_irq_arg(args);   /* the suite boots with sdirq=1 */
    blocks = (rv_hw.initrd_end - rv_hw.initrd) / BSIZE;
    return blocks;
}

int rv_sd_syscall_ok(long num)
{
    if (!guest_sd_syscall_ok(num)) return 0;
    if (pending && num == 4 && arch_sysarg(cur->tf, 1) == 1) {
        char word[4];
        if (arch_sysarg(cur->tf, 3) >= sizeof(word) &&
            copyin(cur, word, arch_sysarg(cur->tf, 2), sizeof(word)) == 0 &&
            word[0] == 'P' && word[1] == 'E' && word[2] == 'E' && word[3] == 'R')
            peer_ran = 1;
    }
    return 1;
}

int guest_sd_transfer(struct dw_mmc *h, unsigned long lba, void *buf, int sectors, int write)
{
    char *p = buf;
    if (!tested && write && p[0] == 'S' && p[1] == 'D' && p[2] == 'I' && p[3] == 'O') {
        if (!h->pause) panic("SD guest: scheduler wait unavailable");
        pending = 1;
        kprintf("SD guest: write pending\n");
        long deadline = arch_clock_ms() + 15000;
        for (int i = 0; !peer_ran && i < 15000 && arch_clock_ms() < deadline; i++)
            h->pause(0);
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
