/* Use SDIO1's primary MBR partition as the kernel's single TFS disk. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "dma.h"
#include "dwmmc.h"

#define SECTORS_PER_BLOCK (BSIZE / SD_SECTOR_SIZE)
static struct dw_mmc sd;
static unsigned long first;
static long blocks;

/* The interrupt path (the default; sdirq=0 polls): the request's thread sleeps on its own
 * kernel stack (docs/OS.md "Kernel stacks") until the controller's
 * interrupt or a timer tick (the DW MSHC has no busy-end interrupt, and
 * a lost interrupt must not hang the request), then goes on where it
 * slept, on whichever hart. While it sleeps other threads run; file
 * system calls take turns (proc.c fs_enter), so none interleave. */
static struct {
    struct proc *owner;                 /* the thread whose request it is */
    long retry_at, since;               /* wake by then even without an interrupt; when it slept */
    int irq, enabled;
} io;

static int sd_irq_wanted;               /* the interrupt path; sdirq=0 among the boot arguments: polling */
static int sd_pio_wanted;               /* sdpio=1: the FIFO path even with an IDMAC */
static void sd_dma_sync(unsigned long pa, long len) { rv_dma_sync(pa, len); }

#define SD_RUN_PAGES 64                 /* a request moves up to 256 KiB (runs of blocks, bio.c) */

/* the IDMAC's bounce buffer (a run of blocks) and descriptor page; the boot's
 * first reads (the MBR, the root's mount) went through the FIFO */
static char *sd_dma_init(void)
{
    if (!sd.read) return "PIO";                     /* no controller behind it (the test's guest) */
    if (sd_pio_wanted) return "PIO (sdpio=1)";
    char *buf = frames_alloc(SD_RUN_PAGES), *desc = frames_alloc(1);
    if (!buf || !desc) return "PIO (no memory for the IDMAC)";
    sd.dma_buf = (unsigned char *)buf;
    sd.dma_pa = (unsigned long)buf;               /* RAM is identity mapped (dma.c) */
    sd.desc = (unsigned int *)desc;
    sd.desc_pa = (unsigned long)desc;
    sd.dma_max = SD_RUN_PAGES * PAGE;         /* a descriptor page holds 128 or 256 of 4 KiB each */
    sd.dma_sync = sd_dma_sync;
    if (!dw_mmc_dma_start(&sd)) { sd.dma_buf = 0; return "PIO (the controller has no IDMAC)"; }
    return sd.dma64 ? "IDMAC (64-bit descriptors)" : "IDMAC (32-bit descriptors)";
}

static char *sd_speed(void)
{
    if (sd.hs) return "high speed (50 MHz)";
    return sd.hs_card ? "25 MHz (high speed needs the IDMAC)" : "25 MHz";
}

void rv_sd_start(void)
{
    if (!blocks) return;
    char *how = sd_dma_init();
    if (sd_irq_wanted && rv_sd_irq_enable() == 0) {
        io.enabled = 1;
        fs_serial = 1;                  /* requests sleep: file system calls take turns */
        kprintf("  SD root: %s, %s, PLIC IRQ %d\n", how, sd_speed(), rv_hw.mmc_irq);
        return;
    }
    kprintf("  SD root: %s, %s, polled\n", how, sd_speed());
}

/* the controller's interrupt (board.c, on the hart kernel.irq.disk names): the sleeping request runs */
void rv_sd_irq(void)
{
    if (!io.owner || !dw_mmc_irq(&sd)) return;
    io.irq = 1;
    if (io.owner->state == P_DISKWAIT) io.owner->state = P_RUNNABLE;
}

/* from the scheduler and the tick: the request's deadline */
void rv_sd_check(void)
{
    if (io.owner && io.owner->state == P_DISKWAIT && !io.irq && arch_clock_ms() >= io.retry_at) {
        rv_sd_timer(0);
        io.owner->state = P_RUNNABLE;
    }
}

/* dw_mmc waits for events (or, with 0, for a busy status to clear):
 * sleep until the interrupt or a millisecond's timer */
static void sd_pause(unsigned int events)
{
    io.irq = 0;
    io.retry_at = arch_clock_ms() + 1;
    io.since = io.retry_at - 1;
    rv_sd_timer(1);                     /* a tick soon, for the deadline */
    cur->state = P_DISKWAIT;
    cur->chan = 0;
    schedule();
    rv_sd_timer(0);
    (void)events;
}

static void sd_begin(void)
{
    if (!io.enabled || !cur || !cur->pid) return;
    io.owner = cur;
    sd.pause = sd_pause;
}

/* once: the card left high speed after a failed transfer, and why */
static void sd_slow_note(void)
{
    if (sd.slowed != 1) return;
    sd.slowed = 2;
    kprintf("sd: a %d-sector %s failed in high speed (%s; events %x status %x idsts %x, %d of %d words): 25 MHz from here\n",
            sd.slow_sectors, sd.slow_write ? "write" : "read", sd.slow_fail ? sd.slow_fail : "no reason noted",
            sd.slow_events, sd.slow_status, sd.slow_idsts, sd.slow_done, sd.slow_words);
}

static void sd_end(void)
{
    sd_slow_note();
    if (!io.owner) return;
    sd.pause = 0;
    io.owner = 0;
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

/* root= among the boot arguments: 0 ramdisk (or none), 1..4 the SD's
 * mmcblk1pN, -1 another disk by name (rv_root_name: nvme0n1p2, found
 * when rv_root_start has started its controller) */
static char root_name[12];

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
    if (len < 1 || len >= (long)sizeof root_name) panic("root=: expected ramdisk or a disk's name (mmcblk1p2, nvme0n1p2)");
    kmemcpy(root_name, (char *)value, len);
    root_name[len] = 0;
    return -1;
}

const char *rv_root_name(void) { return root_name[0] ? root_name : 0; }

/* NAME=1 or NAME=0 among the boot arguments (sdirq, sdpio: five
 * letters); dflt when it is not there */
static int sd_flag_arg(const char *args, const char *name, int dflt)
{
    int on = dflt;
    for (const char *p = args; *p;) {
        while (sep(*p)) p++;
        const char *begin = p;
        while (*p && !sep(*p)) p++;
        if (p - begin == 7 && prefix(begin, name) && begin[5] == '=') on = begin[6] == '1';
    }
    return on;
}

/* mmcblk1, the whole card (blkdev.c, which registers its partitions:
 * mmcblk1p1 is what U-Boot boots, /dev/mmcblk1p1 for bootfat): polled,
 * a page at most a call; it is rare (a kernel update), and while a root
 * request is suspended (rv_sd_busy) the file syscalls that reach this
 * wait for it (rv_sd_syscall_ok) */
static long card_io(struct blkdev *b, long op, long sector, long count, void *buf)
{
    if (io.owner || sector < 0 || count < 1 || count > b->max || sector + count > b->sectors ||
        (op != DISK_READ && op != DISK_WRITE)) return -1;
    long rc = dw_mmc_transfer(&sd, (unsigned long)sector, buf, (int)count, op == DISK_WRITE);
    sd_slow_note();
    return rc;
}

static struct blkdev card = { "mmcblk1", 0, SECTORS_PER_BLOCK, card_io, 0, 1 };

long rv_sd_root(const char *args)
{
    sd_irq_wanted = sd_flag_arg(args, "sdirq", 1);     /* the interrupt path, sleeping: sdirq=0 polls */
    sd_pio_wanted = sd_flag_arg(args, "sdpio", 0);     /* the IDMAC: sdpio=1 moves words by hand */
    int part = root_partition(args);
    if (!part) return 0;
    if (part < 0) {                     /* the root is elsewhere: the card, if there is one, as a disk */
        if (rv_hw.mmc && rv_hw.mmc_clock > 0 && rv_hw.mmc_clock <= 204000000) {
            sd.read = sd_read;
            sd.write = sd_write;
            sd.ms = arch_clock_ms;
            sd.clock_hz = rv_hw.mmc_clock;
            sd.wide = rv_hw.mmc_wide;
            sd.high_speed = rv_hw.mmc_hs;
            sd.fifo_depth = rv_hw.mmc_fifo;
            if (dw_mmc_init(&sd) == 0) {
                card.sectors = (long)sd.sectors;
                sd_dma_init();                      /* the IDMAC for it too: requests up to 256 KiB */
                if (sd.dma_ready) card.max = (int)(sd.dma_max / SD_SECTOR_SIZE);
                blkdev_register(&card);
            }
        }
        return -1;
    }
    if (!rv_hw.mmc) panic("SD root requested but SDIO1 is absent from the FDT");
    if (rv_hw.mmc_clock <= 0 || rv_hw.mmc_clock > 204000000)
        panic("SD root: invalid CIU clock");
    sd.read = sd_read;
    sd.write = sd_write;
    sd.ms = arch_clock_ms;
    sd.clock_hz = rv_hw.mmc_clock;
    sd.wide = rv_hw.mmc_wide;
    sd.high_speed = rv_hw.mmc_hs;
    sd.fifo_depth = rv_hw.mmc_fifo;
    if (dw_mmc_init(&sd) < 0) panic("SD root: card initialization failed");
    unsigned long count;
    if (dw_mmc_partition(&sd, part, &first, &count) < 0 || count < SECTORS_PER_BLOCK)
        panic("SD root: invalid MBR partition");
    blocks = (long)(count / SECTORS_PER_BLOCK);
    kprintf("  root disk: mmcblk1p%d, %ld TFS blocks (%d-bit bus)\n",
            part, blocks, sd.wide ? 4 : 1);
    /* the card itself, its partitions with it: mmcblk1p1 holds what
     * U-Boot boots (Image), so the system can update its own kernel */
    card.sectors = (long)sd.sectors;
    blkdev_register(&card);
    char pn[12] = "mmcblk1p0";
    pn[8] = (char)('0' + part);
    if ((blkdev_root = blkdev_find(pn)) != 0) blkdev_root->mounted = 1;   /* no raw writes under the root */
    return blocks;
}

long rv_sd_blocks(void) { return blocks; }
int rv_sd_card(void) { return card.sectors != 0; }   /* the card was set up (pmap.c maps its registers) */

long rv_sd_io(long op, long block, void *buf)
{
    if (block < 0 || block >= blocks || (op != DISK_READ && op != DISK_WRITE)) return -1;
    unsigned long lba = first + (unsigned long)block * SECTORS_PER_BLOCK;
    int irq = io.enabled && cur && cur->pid;   /* sd_begin takes the interrupt path */
    sd_begin();
    int rc = dw_mmc_transfer(&sd, lba, buf, SECTORS_PER_BLOCK, op == DISK_WRITE);
    sd_end();
    if (rc < 0)                         /* where the SD failed: bio.c then says "disk error" */
        kprintf("sd: %s block %ld (sector %ld, %s, %s): %s; events %x status %x idsts %x, %d of %d words\n",
                op == DISK_WRITE ? "write" : "read", block, (long)lba, irq ? "interrupts" : "polled",
                sd.dma_ready ? "IDMAC" : "PIO", sd.fail ? sd.fail : "no reason noted", sd.fail_events,
                sd.fail_status, sd.fail_idsts, sd.fail_done, sd.fail_words);
    return rc;
}

/* n blocks from blk on, the pages scattered (a run, bio.c): through the
 * IDMAC's bounce buffer, filled or emptied here, in one multi-block
 * request. -1 where the buffer is not there or too small, or the card
 * takes no multi-block commands: bio.c does them one by one then. */
long rv_sd_iov(long op, long blk, long n, void **pages)
{
    if (!sd.dma_buf || !sd.dma_ready || sd.single_only || n < 1 || n * PAGE > sd.dma_max ||
        blk < 0 || blk + n > blocks || (op != DISK_READ && op != DISK_WRITE)) return -1;
    unsigned char *st = sd.dma_buf;
    if (op == DISK_WRITE) for (long i = 0; i < n; i++) kmemcpy(st + i * PAGE, pages[i], PAGE);
    sd_begin();
    int rc = dw_mmc_transfer(&sd, first + (unsigned long)blk * SECTORS_PER_BLOCK, st, (int)(n * SECTORS_PER_BLOCK), op == DISK_WRITE);
    sd_end();
    if (rc < 0) {                       /* bio.c goes block by block then: say why once */
        static int told;
        if (!told++) kprintf("sd: a run of %ld blocks at %ld (%s): %s; block by block from here\n", n, blk,
                             op == DISK_WRITE ? "write" : "read", sd.fail ? sd.fail : "no reason noted");
        return -1;
    }
    if (op == DISK_READ) for (long i = 0; i < n; i++) kmemcpy(pages[i], st + i * PAGE, PAGE);
    return 0;
}

long rv_sd_iov_max(void) { return sd.dma_buf && sd.dma_ready && !sd.single_only ? sd.dma_max / PAGE : 0; }

long rv_sd_flush(void)
{
    sd_begin();
    int rc = dw_mmc_flush(&sd);
    sd_end();
    return rc == 0 ? 0 : -2;
}
#endif

/* Is the kernel stuck? 0 while it moves, else why not: a hart without a
 * tick, the kernel lock held, or processes waiting for the SD while no
 * request starts, each for STALL_MS. Hart 0's tick asks once a second
 * and feeds the watchdog only while the answer is 0 (board.c): hart 0's
 * own tick going on is not enough. The first time, the console gets who
 * holds what: a hart stuck with the lock never sees an interrupt, so
 * only another hart can tell. */
#define STALL_MS 30000
static char *stall_why(long now)
{
    static long seen_since, moved_at;
    for (int h = 0; h < ncpu; h++)
        if (cpus[h].online && cpus[h].tick_ms && now - cpus[h].tick_ms >= STALL_MS) return "a hart has no tick";
    if (bkl_owner && now - bkl_since >= STALL_MS) return "the kernel lock is held";
    int n = 0;
    for (int i = 0; i < nprocs; i++) if (PROC_AT(i).state == P_DISKWAIT) n++;
    if (!n || io.since != seen_since) { seen_since = io.since; moved_at = now; }
    if (now - moved_at >= STALL_MS) return "processes wait for the SD and no request moves";
    if (fs_lock_wait(now) >= STALL_MS) return "the file system lock is held while others queue";
    return 0;
}

static void stall_report(char *why, long now)
{
    kprintf("hang: %s (30 s); lock held by hart %ld for %ld ms (pid %d); SD request %s, pid %d, hart %d, %ld ms\n",
            why, bkl_owner - 1, bkl_owner ? now - bkl_since : 0, bkl_pid,
            io.owner ? "in flight" : "none", io.owner ? io.owner->pid : -1, -1, now - io.since);
    for (int h = 0; h < ncpu; h++) {
        struct proc *p = cpus[h].cur;
        kprintf("hang:   hart %d: pid %d (%s) state %d, idle %d, last tick %ld ms ago\n", h,
                p ? p->pid : -1, p ? p->name : "-", p ? p->state : -1, cpus[h].idle, now - cpus[h].tick_ms);
    }
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state == P_DISKWAIT) kprintf("hang:   pid %d (%s) waits for the SD\n", PROC_AT(i).pid, PROC_AT(i).name);
    if (rv_hw.mmc)
        kprintf("hang:   SD intmask %x events %x status %x\n", sd_read(0x24), sd_read(0x44), sd_read(0x48));
    kprintf("hang: the watchdog is no longer fed: the board resets within two minutes\n");
}

int rv_stalled(long now)
{
    static int told;
    char *why = stall_why(now);
    if (!why) { told = 0; return 0; }
    if (!told) { told = 1; stall_report(why, now); }
    return 1;
}
