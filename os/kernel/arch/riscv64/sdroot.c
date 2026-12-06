/* Use SDIO1's primary MBR partition as the kernel's single TFS disk. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "dwmmc.h"

#define SECTORS_PER_BLOCK (BSIZE / SD_SECTOR_SIZE)
static struct dw_mmc sd;
static unsigned long first;
static long blocks;
static unsigned long boot_first, boot_count;   /* the boot partition, mmcblk1p1 */

extern long rv_harts[2 * NCPU];
void rv_sd_suspend(long *saved_sp, long spare_top);
void rv_sd_resume(long saved_sp);

static struct {
    struct proc *owner;
    long spare_top, original_top, saved_sp, saved_pt, retry_at;
    int hart, irq, deferred, blocked, restarted, from_user, namei_err, unlock_ok;
} io;

static int sd_irq_wanted;               /* the boot argument sdirq=1 */

/* The interrupt-driven path (the request sleeps with the big kernel
 * lock released) gave disk errors on the owner's VisionFive 2 from its
 * first writes; polling is the default until it is fixed. */
void rv_sd_start(void)
{
    if (!blocks) return;
    if (sd_irq_wanted && rv_sd_irq_enable() == 0) {
        char *stack = frames_alloc(KSTACK_PAGES);
        if (stack) {
            io.spare_top = (long)stack + KSTACK_PAGES * PAGE;
            kprintf("  SD root: PLIC IRQ %d\n", rv_hw.mmc_irq);
            return;
        }
    }
    kprintf("  SD root: polled FIFO\n");
}

int rv_sd_busy(void) { return io.owner != 0; }

void rv_sd_defer(void)
{
    io.deferred = 1;
    cur->state = P_DISKWAIT;
}

/* TFS and the open-file layer rely on a whole kernel operation being
 * serialized. Keep file and VM changes out while its continuation is
 * live. Established stream I/O and poll can serve the console and SSH. */
int rv_sd_syscall_ok(long num)
{
    if (!io.owner) return 1;
    if (cur->tg == io.owner->tg) return 0;
    if (num == 9 || num == 19 || num == 39) return 1;    /* getpid, clock, poll */
    if (num != 3 && num != 4) return 0;                 /* read or write */
    struct file *f = fd_get(cur->tg, arch_sysarg(cur->tf, 1));
    if (!f || f->type == FD_PIPE || f->type == FD_SOCKET) return 1;
    return file_tty(f) || (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_PTM);
}

void rv_sd_irq(void)
{
    if (!io.owner || !dw_mmc_irq(&sd)) return;
    io.irq = 1;
    if (this_cpu != io.hart) arch_ipi(io.hart);
}

void rv_sd_check(void)
{
    if (!io.saved_sp || this_cpu != io.hart ||
        (!io.irq && arch_clock_ms() < io.retry_at)) return;
    long saved_sp = io.saved_sp;
    io.saved_sp = 0;
    rv_sd_timer(0);
    rv_harts[2 * this_cpu] = io.original_top;
    if (cur->state == P_RUNNING) cur->state = P_RUNNABLE;
    cur = io.owner;
    cur->state = P_RUNNING;
    curtf = (long)cur->tf;
    arch_pt_switch(io.saved_pt);
    blocked = io.blocked;
    restarted = io.restarted;
    irq_from_user = io.from_user;
    namei_err = io.namei_err;
    cpus[this_cpu].unlock_ok = io.unlock_ok;
    need_resched = 1;
    rv_sd_resume(saved_sp);
}

void rv_sd_schedule(void)
{
    irq_from_user = 0;
    handle_irqs();                        /* an event may already be pending */
    schedule();
    trap_return();                        /* smp_exit releases the BKL */
}

static void sd_pause(unsigned int events)
{
    io.hart = this_cpu;
    io.irq = 0;
    /* Classic DW MSHC has a DAT0 busy status bit but no busy-end IRQ.
     * A timer wake also covers a missing controller interrupt. */
    io.retry_at = arch_clock_ms() + 1;
    if (!events) rv_sd_timer(1);
    io.blocked = blocked;
    io.restarted = restarted;
    io.from_user = irq_from_user;
    io.namei_err = namei_err;
    io.unlock_ok = cpus[this_cpu].unlock_ok;
    io.saved_pt = arch_pt_current();
    cpus[this_cpu].unlock_ok = 0;
    io.original_top = rv_harts[2 * this_cpu];
    rv_harts[2 * this_cpu] = io.spare_top;
    cur->state = P_DISKWAIT;
    rv_sd_suspend(&io.saved_sp, io.spare_top);
}

static void sd_begin(void)
{
    if (!io.spare_top || !cur || !cur->pid) return;
    io.owner = cur;
    sd.pause = sd_pause;
}

static void sd_end(void)
{
    if (!io.owner) return;
    sd.pause = 0;
    io.owner = 0;
    if (!io.deferred) return;
    io.deferred = 0;
    for (int i = 0; i < NPROC; i++)
        if (proc[i].state == P_DISKWAIT) proc[i].state = P_RUNNABLE;
}

static long sd_reg(int reg)
{
    long addr = rv_hw.mmc + reg;
    return rv_board_mapped ? rv_device_va(RV_MMC_SLOT, addr) : addr;
}

static unsigned int sd_read(int reg) { return rv_mmio_read(sd_reg(reg)); }
static void sd_write(int reg, unsigned int val) { rv_mmio_write(sd_reg(reg), val); }

static int sep(char c) { return c == ' ' || c == '\t'; }

static int prefix(const char *s, const char *want)
{
    while (*want && *s == *want) { s++; want++; }
    return !*want;
}

static int root_partition(const char *args)
{
    const char *value = 0;
    long len = 0;
    for (const char *p = args; *p;) {
        while (sep(*p)) p++;
        const char *begin = p;
        while (*p && !sep(*p)) p++;
        if (p - begin >= 5 && prefix(begin, "root=")) {
            value = begin + 5;
            len = p - value;
        }
    }
    if (!value || (len == 7 && prefix(value, "ramdisk"))) return 0;
    if (len == 9 && prefix(value, "mmcblk1p") && value[8] >= '1' && value[8] <= '4')
        return value[8] - '0';
    panic("expected root=ramdisk or root=mmcblk1p1 through mmcblk1p4");
    return 0;
}

/* sdirq=1 among the boot arguments */
static int sd_irq_arg(const char *args)
{
    int on = 0;
    for (const char *p = args; *p;) {
        while (sep(*p)) p++;
        const char *begin = p;
        while (*p && !sep(*p)) p++;
        if (p - begin == 7 && prefix(begin, "sdirq=")) on = begin[6] == '1';
    }
    return on;
}

long rv_sd_root(const char *args)
{
    sd_irq_wanted = sd_irq_arg(args);
    int part = root_partition(args);
    if (!part) return 0;
    if (!rv_hw.mmc) panic("SD root requested but SDIO1 is absent from the FDT");
    if (rv_hw.mmc_clock <= 0 || rv_hw.mmc_clock > 204000000)
        panic("SD root: invalid CIU clock");
    sd.read = sd_read;
    sd.write = sd_write;
    sd.ms = arch_clock_ms;
    sd.clock_hz = rv_hw.mmc_clock;
    sd.wide = rv_hw.mmc_wide;
    sd.fifo_depth = rv_hw.mmc_fifo;
    if (dw_mmc_init(&sd) < 0) panic("SD root: card initialization failed");
    unsigned long count;
    if (dw_mmc_partition(&sd, part, &first, &count) < 0 || count < SECTORS_PER_BLOCK)
        panic("SD root: invalid MBR partition");
    blocks = (long)(count / SECTORS_PER_BLOCK);
    kprintf("  root disk: mmcblk1p%d, %ld TFS blocks (%d-bit PIO)\n",
            part, blocks, sd.wide ? 4 : 1);
    /* the first partition holds what U-Boot boots (Image): /dev/mmcblk1p1
     * writes it, so the system can update its own kernel */
    if (part != 1 && dw_mmc_partition(&sd, 1, &boot_first, &boot_count) == 0 &&
        (boot_first + boot_count <= first || first + count <= boot_first))   /* never over the root */
        kprintf("  boot partition: mmcblk1p1, %ld sectors (/dev/mmcblk1p1)\n", (long)boot_count);
    else
        boot_count = 0;
    return blocks;
}

long rv_sd_blocks(void) { return blocks; }

long rv_sd_io(long op, long block, void *buf)
{
    if (block < 0 || block >= blocks || (op != DISK_READ && op != DISK_WRITE)) return -1;
    unsigned long lba = first + (unsigned long)block * SECTORS_PER_BLOCK;
    int irq = io.spare_top && cur && cur->pid;   /* sd_begin takes the interrupt path */
    sd_begin();
    int rc = dw_mmc_transfer(&sd, lba, buf, SECTORS_PER_BLOCK, op == DISK_WRITE);
    sd_end();
    if (rc < 0)                         /* where the SD failed: bio.c then says "disk error" */
        kprintf("sd: %s block %ld (sector %ld, %s): %s; events %x status %x, %d of %d words\n",
                op == DISK_WRITE ? "write" : "read", block, (long)lba, irq ? "interrupts" : "polled",
                sd.fail ? sd.fail : "no reason noted", sd.fail_events, sd.fail_status,
                sd.fail_done, sd.fail_words);
    return rc;
}

long rv_sd_boot_sectors(void) { return (long)boot_count; }

/* One 512-byte sector of the boot partition, polled: it is rare (a kernel
 * update), and while a root request is suspended (rv_sd_busy) the file
 * syscalls that reach this wait for it (rv_sd_syscall_ok). */
long rv_sd_boot_sector(long op, long sector, void *buf)
{
    if (sector < 0 || (unsigned long)sector >= boot_count || (op != DISK_READ && op != DISK_WRITE)) return -1;
    if (io.owner) return -1;            /* never inside a suspended root request */
    return dw_mmc_transfer(&sd, boot_first + (unsigned long)sector, buf, 1, op == DISK_WRITE);
}

long rv_sd_flush(void)
{
    sd_begin();
    int rc = dw_mmc_flush(&sd);
    sd_end();
    return rc == 0 ? 0 : -2;
}
#endif
