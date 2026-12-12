/* Drivers used by the standard SBI/FDT entry (image.tas). */
#include "../../kernel.h"
#ifdef __riscv
#include <sys/boot.h>
#include <errno.h>
#include "board.h"
#include "power.h"

#define SBI_TIME   0x54494d45L
#define SBI_IPI    0x735049L
#define SBI_HSM    0x48534dL
#define SBI_RFENCE 0x52464e43L

#define UART_DATA 0
#define UART_IER  1
#define UART_FCR  2
#define UART_LCR  3
#define UART_MCR  4
#define UART_LSR  5
#define UART_IIR  2                     /* read: the interrupt the UART raises */
#define UART_USR  31                    /* DesignWare: status; reading it ends a busy-detect interrupt */
#define LSR_RX    1
#define LSR_TX    32
#define LSR_EMPTY 64
#define UART_RXQ 4096

struct rv_board_info rv_hw;
int rv_board, rv_board_mapped;
long rv_ram_base = 0x80000000L;
static struct bootinfo bi;
static int onlcr = 1, rx_waiting, rx_enabled;
static unsigned char rx_queue[UART_RXQ];
static unsigned int rx_head, rx_tail;
static long started;

extern char _text[], _end[];

long rv_device_va(int slot, long addr)
{
    return RV_IO_VA + slot * RV_MEGAPAGE + addr % RV_MEGAPAGE;
}

unsigned int rv_mmio_read(long addr)
{
    unsigned int value = *(volatile unsigned int *)addr;
    rv_io_fence();
    return value;
}

void rv_mmio_write(long addr, unsigned int value)
{
    *(volatile unsigned int *)addr = value;
    rv_io_fence();
}

static long uart_addr(int reg)
{
    long base = rv_board_mapped ? RV_IO_VA + rv_hw.uart % RV_MEGAPAGE : rv_hw.uart;
    return base + (reg << rv_hw.uart_shift);
}

static unsigned int uart_read(int reg)
{
    long addr = uart_addr(reg);
    if (rv_hw.uart_width == 4) return *(volatile unsigned int *)addr;
    return *(volatile unsigned char *)addr;
}

static void uart_write(int reg, unsigned int val)
{
    long addr = uart_addr(reg);
    if (rv_hw.uart_width == 4) *(volatile unsigned int *)addr = val;
    else *(volatile unsigned char *)addr = (unsigned char)val;
}

static void uart_clear_busy(void);

static void uart_init(void)
{
    uart_write(UART_LCR, 3);          /* 8N1, DLAB clear */
    uart_write(UART_IER, 0);
    long divisor = (rv_hw.uart_clock + 921600) / 1843200;   /* 115200 baud, 16x */
    if (divisor > 0 && divisor <= 65535) {
        uart_write(UART_LCR, 131);    /* divisor latch access */
        uart_write(UART_DATA, (unsigned int)(divisor & 255));
        uart_write(UART_IER, (unsigned int)(divisor >> 8));
        uart_write(UART_LCR, 3);
    }
    uart_write(UART_FCR, 7);          /* enable FIFO, clear both FIFOs */
    uart_write(UART_MCR, 8);          /* OUT2 enables IRQ on a 16550 */
    rv_io_fence();
    uart_clear_busy();                /* the LCR writes above, if a byte was coming in */
}

/* The console's rescue: three ^\ and then B on the serial line reboot
 * the board at once, from the UART's own receive path, whatever the
 * processes and the terminal are doing (as Linux's SysRq-b): the
 * remote lab's reset when the system is stuck but still takes
 * interrupts; the watchdog covers the rest. */
static void rescue_char(unsigned int c)
{
    static int seen;
    if (c == 0x1c) { if (seen < 3) seen++; return; }
    if (seen == 3 && c == 'B') {
        kprintf("\nconsole: rescue reboot\n");
        arch_halt(254);
    }
    seen = 0;
}

/* The VisionFive 2's UART is a DesignWare 8250: an LCR write while it
 * receives raises a busy-detect interrupt (IIR 7), which only a read of
 * USR ends - reading the data does not. uart_init writes LCR, so a key
 * pressed as the kernel started left that interrupt up for good: the
 * handler ran again at once, with the big lock held, some 500,000 times
 * a second (the lock wait report: "in irq 2"), until the watchdog
 * reset the board. As Linux's 8250_dw. QEMU's 16550 has no USR. */
static void uart_clear_busy(void)
{
    if (rv_board && (uart_read(UART_IIR) & 15) == 7) (void)uart_read(UART_USR);
}

static void uart_receive(void)
{
    while (rx_tail - rx_head < UART_RXQ && (uart_read(UART_LSR) & LSR_RX)) {
        unsigned int c = uart_read(UART_DATA) & 255;
        rescue_char(c);
        if (c) rx_queue[rx_tail++ % UART_RXQ] = (unsigned char)c;
    }
    int enable = rx_tail - rx_head < UART_RXQ;
    if (rv_hw.plic_context >= 0 && rx_enabled != enable) {
        uart_write(UART_IER, (unsigned int)enable);
        rv_io_fence();
        rx_enabled = enable;
    }
}

static void uart_put(int c)
{
    /* Console output holds the kernel lock. Empty the hardware RX FIFO
     * while waiting for TX, even if the line discipline has a line ready. */
    uart_receive();
    while (!(uart_read(UART_LSR) & LSR_TX)) uart_receive();
    uart_write(UART_DATA, (unsigned int)c);
    rv_io_fence();
}

void arch_cons_putc(int c)
{
    if (!rv_board) { MMIO(R_CON_OUT) = c; return; }
    if (onlcr && c == '\n') uart_put('\r');
    uart_put(c);
}

void arch_cons_onlcr(int on)
{
    if (rv_board) onlcr = on;
    else MMIO(R_CON_MODE) = on;
}

long arch_cons_getc(void)
{
    if (!rv_board) return MMIO(R_CON_IN);
    uart_receive();
    if (rx_head != rx_tail) {
        unsigned int c = rx_queue[rx_head++ % UART_RXQ];
        uart_receive();
        return c;
    }
    int usb = rv_usb_cons_getc();
    if (usb) return usb;
    rx_waiting = 1;
    return 0;
}

extern int usb_irq;                     /* xhci.c */

static volatile unsigned int *plic_reg(long off)
{
    return (volatile unsigned int *)((rv_board_mapped ? RV_PLIC_VA : rv_hw.plic) + off);
}

/* Interrupt steering: each hart claims from its own S-mode context, and
 * each device's source is enabled in the context of one hart, the one
 * irq_hart[] names for its slot (sysctl kernel.irq.*). The claim and
 * completion use the BKL. IRQ_NET identifies the claimed port. */
static int slot_irq(int slot)
{
    switch (slot) {
    case IRQS_CONSOLE: return rv_hw.uart_irq;
    case IRQS_NET0: return rv_hw.gmac[0].irq;
    case IRQS_NET1: return rv_hw.gmac[1].irq;
    case IRQS_DISK: return rv_hw.mmc_irq;
    case IRQS_USB: return usb_irq;
    }
    return 0;
}
static int slot_on[IRQ_SLOTS];          /* its driver asked for it (plic_enable) */
static long irq_count[IRQ_SLOTS][NCPU];
static long sei_seen[NCPU], sei_empty[NCPU];   /* SEIP pending at a poll; its claim gave nothing */

static int ctx_of(int hart) { return hart >= 0 && hart < NCPU ? rv_hw.plic_ctx[hart] : -1; }
static long ctx_enable(int ctx, int irq) { return 0x2000L + ctx * 128L + 4 * (irq / 32); }
/* a PLIC to program: a board's, from its tree (QEMU's own port and the
 * emulator have none, and their plic_context is not set to -1 there) */
static int plic_ok(void) { return rv_board && rv_hw.plic > 0 && rv_hw.plic_context >= 0; }
static long ctx_threshold(int ctx) { return 0x200000L + ctx * 4096L; }
static long ctx_claim(int ctx) { return ctx_threshold(ctx) + 4; }

/* The PLIC ignores completion from a context with the source
 * disabled. Keep its enable bit until the batch gives up the claim.
 * BKL protects both the pending change and net_port. */
static int reroute[2];

/* source irq on in hart's context and off in every other's */
static void route(int irq, int hart, int on)
{
    for (int h = 0; h < ncpu; h++) {
        int p = net_port[h] - 1;
        if (p >= 0 && rv_hw.gmac[p].irq == irq) { reroute[p] = 1; return; }
    }
    unsigned int mask = 1U << (irq % 32);
    for (int h = 0; h < NCPU; h++) {
        int c = ctx_of(h);
        if (c < 0) continue;
        volatile unsigned int *reg = plic_reg(ctx_enable(c, irq));
        if (on && h == hart) *reg |= mask;
        else *reg &= ~mask;
    }
    rv_io_fence();
}

/* the hart a slot's interrupt goes to: the one asked for when it has a
 * context and is online, else hart 0 (at boot, before the others run) */
static int slot_hart(int slot)
{
    long h = irq_hart[slot];
    return h > 0 && h < ncpu && cpus[h].online && ctx_of((int)h) >= 0 ? (int)h : 0;
}

static void plic_init(void)
{
    int irq = rv_hw.uart_irq;
    if (rv_hw.plic_context >= 0 && irq > 0 && irq <= rv_hw.plic_sources &&
        rv_hw.plic_sources < 1024) {
        for (int h = 0; h < NCPU; h++) {
            int c = ctx_of(h);
            if (c < 0) continue;
            for (int i = 0; i <= rv_hw.plic_sources / 32; i++) *plic_reg(0x2000L + c * 128L + 4 * i) = 0;
            *plic_reg(ctx_threshold(c)) = 0;           /* threshold: every priority */
        }
        *plic_reg(4 * irq) = 1;                       /* UART priority */
        slot_on[IRQS_CONSOLE] = 1;
        route(irq, slot_hart(IRQS_CONSOLE), 1);
    } else rv_hw.plic_context = -1;
    uart_receive();
}

static int plic_enable(int irq, int on)
{
    if (rv_hw.plic_context < 0 || irq <= 0 || irq > rv_hw.plic_sources ||
        irq == rv_hw.uart_irq) return -ENODEV;
    int slot = -1;
    for (int k = 0; k < IRQ_SLOTS; k++) if (slot_irq(k) == irq) slot = k;
    if (on) *plic_reg(4 * irq) = 1;
    if (slot >= 0) slot_on[slot] = on;
    route(irq, slot >= 0 ? slot_hart(slot) : 0, on);
    return 0;
}

/* sysctl kernel.irq.*: move a slot's interrupt to another hart */
int arch_irq_route(int slot, int hart)
{
    if (slot < 0 || slot >= IRQ_SLOTS || hart < 0 || hart >= ncpu) return -EINVAL;
    if (!plic_ok() || ctx_of(hart) < 0 || !cpus[hart].online) return -ENODEV;
    irq_hart[slot] = hart;
    int irq = slot_irq(slot);
    if (irq > 0 && slot_on[slot]) route(irq, hart, 1);
    return 0;
}

/* a hart coming online: its own context opened, then the slots that
 * go to it. OpenSBI's warm start of the hart (hart_start) sets that
 * context's threshold to 7, masking every source, after plic_init set
 * it to 0 from hart 0 (QEMU's firmware leaves it alone), so the hart
 * sets it again itself, as Linux's PLIC driver does when a CPU starts. */
void arch_irq_spread(void)
{
    if (!plic_ok()) return;
    int c = ctx_of((int)arch_hartid());
    if (c >= 0) {
        *plic_reg(ctx_threshold(c)) = 0;
        rv_io_fence();
    }
    for (int k = 0; k < IRQ_SLOTS; k++)
        if (slot_on[k] && slot_irq(k) > 0) route(slot_irq(k), slot_hart(k), 1);
}

/* /proc/interrupts: slot i's source, name and counts per hart; 0 past the last */
int arch_irq_row(int i, long *irq, char **name, long *counts)
{
    static char *names[IRQ_SLOTS] = { "uart", "gmac0", "gmac1", "sd", "usb" };
    if (i < 0 || i >= IRQ_SLOTS) return 0;
    *irq = slot_on[i] ? slot_irq(i) : 0;
    *name = names[i];
    for (int h = 0; h < NCPU; h++) counts[h] = irq_count[i][h];
    return 1;
}

/* /proc/interrupts' PLIC rows: each hart's S-mode context, the polls
 * that found its external interrupt pending, and those whose claim
 * gave nothing (another hart took it, or a context that is not the
 * hart's); 0 past the last */
int rv_irq_diag(int row, char **label, char **desc, long *counts)
{
    if (!plic_ok() || row < 0 || row > 3) return 0;
    static char *labels[4] = { "CTX", "THR", "SEI", "EMP" };
    static char *descs[4] = { "PLIC        S-mode context", "PLIC        its priority threshold",
                              "PLIC        external interrupt pending", "PLIC        claims that gave nothing" };
    *label = labels[row];
    *desc = descs[row];
    for (int h = 0; h < NCPU; h++) {
        int c = ctx_of(h);
        counts[h] = row == 0 ? c : row == 1 ? (c < 0 ? -1 : (long)*plic_reg(ctx_threshold(c))) :
                    row == 2 ? sei_seen[h] : sei_empty[h];
    }
    return 1;
}

int rv_gmac_irq_enable(int port, int on) { return plic_enable(rv_hw.gmac[port].irq, on); }
int rv_pci_irq_enable(int irq) { return plic_enable(irq, 1); }

int rv_sd_irq_enable(void)
{
    if (rv_hw.mmc_irq == rv_hw.gmac[0].irq || rv_hw.mmc_irq == rv_hw.gmac[1].irq) return -ENODEV;
    return plic_enable(rv_hw.mmc_irq, 1);
}

static int usb_input;

/* an interrupt for this hart: its own context's claim */
long rv_board_irq_pending(void)
{
    long h = arch_hartid();
    if (h == 0) {
        if (rv_hw.plic_context < 0) uart_receive();
        if (rx_waiting && rx_head != rx_tail) {
            rx_waiting = 0;
            return IRQ_CON;
        }
    }
    int c = ctx_of((int)h);
    if (rv_hw.plic_context < 0 || c < 0) return 0;
    if (!(rv_sip() & 512)) return 0;
    if (h >= 0 && h < NCPU) sei_seen[h]++;
    volatile unsigned int *claim = plic_reg(ctx_claim(c));
    unsigned int irq = *claim;
    if (!irq) {
        if (h >= 0 && h < NCPU) sei_empty[h]++;
        return 0;
    }
    rv_io_fence();
    for (int k = 0; k < IRQ_SLOTS; k++) if ((unsigned int)slot_irq(k) == irq) irq_count[k][h]++;
    int con = 0;
    if (irq == (unsigned int)rv_hw.uart_irq) {
        uart_clear_busy();
        uart_receive();
        rx_waiting = 0;
        con = 1;
    }
    else if (irq == (unsigned int)rv_hw.gmac[0].irq || irq == (unsigned int)rv_hw.gmac[1].irq) {
        net_port[h] = irq == (unsigned int)rv_hw.gmac[0].irq ? 1 : 2;
        irq_dispatch(IRQ_NET);
    }
    else if (irq == (unsigned int)rv_hw.mmc_irq) rv_sd_irq();
    else if ((int)irq == usb_irq && rv_usb_irq()) usb_input = 1;
    *claim = irq;
    rv_io_fence();
    if (net_port[h]) {
        int p = net_port[h] - 1;
        net_port[h] = 0;
        if (reroute[p]) {
            int slot = p ? IRQS_NET1 : IRQS_NET0;
            reroute[p] = 0;
            route(irq, slot_hart(slot), slot_on[slot]);
        }
    }
    if (usb_input) { usb_input = 0; return IRQ_CON; }   /* a USB keyboard typed */
    return con ? IRQ_CON : 0;
}

extern long rv_probe_instret(void), rv_read_instret(void);
extern long rv_probe_cycle(void), rv_read_cycle(void);
static int instret_ok[NCPU];
static unsigned long instret_start[NCPU];
static long cycle_start[NCPU];

void rv_counter_init(void)
{
    if (!rv_board) return;
    long h = arch_hartid(), count = rv_probe_instret();
    cycle_start[h] = rv_probe_cycle();
    instret_ok[h] = count != -1;
    instret_start[h] = (unsigned long)count;
}

int rv_instret_available(void) { return instret_ok[arch_hartid()]; }

long arch_instret(void)
{
    if (!rv_board) return MMIO(R_INSTRET);
    if (!rv_instret_available()) return 0;
    unsigned long count = (unsigned long)rv_read_instret() - instret_start[arch_hartid()];
    return (long)(count / 1000);
}

long rv_cycle_count(void)
{
    long start = cycle_start[arch_hartid()];
    return start == -1 ? -1 : (long)(((unsigned long)rv_read_cycle() - (unsigned long)start) / 1000);
}

long arch_disk_blocks(void) { return rv_board ? bi.disk_blocks : MMIO(R_BLK_SIZE); }

/* root=NAME of a disk the SD path does not drive (nvme0n1p2): start the
 * PCIe hosts, whose scans attach the drivers, and take the disk of that
 * name as the root, a TFS block BSIZE / 512 sectors (main.c, before
 * fs_init) */
static struct blkdev *root_disk;

void rv_root_start(void)
{
    const char *name = rv_root_name();
    if (!rv_board || !name) return;
    rv_pci_init();
    rv_pci_init1();
    struct blkdev *b = blkdev_find((char *)name);
    if (!b) panic("root=: no disk of that name (cat /proc/partitions on a running system)");
    if (b->max < BSIZE / 512) panic("root=: the disk moves less than a block at a time");
    root_disk = blkdev_root = b;
    b->mounted = 1;
    bi.disk_blocks = b->sectors / (BSIZE / 512);
    kprintf("  root disk: %s, %ld TFS blocks\n", b->name, bi.disk_blocks);
}

long arch_disk_io(long op, long blk, void *buf)
{
    if (root_disk) {
        if (blk < 0 || blk >= bi.disk_blocks) return -1;
        return root_disk->io(root_disk, op, blk * (BSIZE / 512), BSIZE / 512, buf) == 0 ? 0 : -1;
    }
    if (!rv_board) {
        MMIO(R_BLK_SECT) = blk;
        MMIO(R_BLK_BUF) = (long)buf;
        MMIO(R_BLK_CMD) = op;
        return MMIO(R_BLK_STAT);
    }
    if (rv_sd_blocks()) return rv_sd_io(op, blk, buf);
    if (blk < 0 || blk >= bi.disk_blocks) return -1;
    char *block = (char *)(rv_hw.initrd + blk * PAGE);
    if (op == DISK_READ) kmemcpy(buf, block, PAGE);
    else if (op == DISK_WRITE) kmemcpy(block, buf, PAGE);
    else return -1;
    return 0;
}

/* an Image booted with its root on a disk (the card or an NVMe drive),
 * not a RAM disk: U-Boot took it from that disk's FAT partition, and
 * the disk's slots say which kernel it is (QEMU virt's -kernel with an
 * initrd root is no slot's) */
int rv_root_on_disk(void) { return rv_board && (root_disk || rv_sd_blocks() > 0); }

/* runs of root blocks in one request: a root on a block device whose
 * driver points its DMA at scattered pages (NVMe) */
long arch_disk_iov_max(void)
{
    if (rv_sd_blocks()) { long n = rv_sd_iov_max(); return n > 64 ? 64 : n; }
    if (!root_disk || !root_disk->iov) return 0;
    long n = root_disk->max / (BSIZE / 512);
    return n > 64 ? 64 : n;
}

long arch_disk_start(long op, long blk, long n, void **pages)
{
    if (rv_sd_blocks() || !root_disk || !root_disk->start || blk < 0 || blk + n > bi.disk_blocks) return -1;
    return root_disk->start(root_disk, op, blk * (BSIZE / 512), n, pages);
}

long arch_disk_finish(long tag) { return root_disk && root_disk->finish ? root_disk->finish(root_disk, tag) : -1; }

long arch_disk_iov(long op, long blk, long n, void **pages)
{
    if (rv_sd_blocks()) return rv_sd_iov(op, blk, n, pages);
    if (!root_disk || !root_disk->iov || blk < 0 || blk + n > bi.disk_blocks) return -1;
    return root_disk->iov(root_disk, op, blk * (BSIZE / 512), n, pages) == 0 ? 0 : -1;
}

long arch_disk_flush(void)
{
    if (root_disk) return blkdev_flush(root_disk) == 0 ? 0 : -2;
    if (rv_board) return rv_sd_blocks() ? rv_sd_flush() : 0;
    MMIO(R_BLK_CMD) = 0;
    return MMIO(R_BLK_STAT);
}

long arch_clock_ms(void)
{
    if (!rv_board) return MMIO(R_CLOCK);
    long elapsed = rv_time() - started;
    return elapsed / rv_hw.timebase * 1000 + elapsed % rv_hw.timebase * 1000 / rv_hw.timebase;
}

static void uart_drain(void)
{
    while (!(uart_read(UART_LSR) & LSR_EMPTY)) ;
}

void rv_power_console(const char *msg)
{
    while (*msg) arch_cons_putc(*msg++);
    uart_drain();
}

static void heartbeat_write(int on)
{
    if (rv_board_mapped && rv_hw.heartbeat_gpio) {
        long gpio = rv_device_va(RV_AON_GPIO_SLOT, rv_hw.heartbeat_gpio);
        rv_heartbeat_output(gpio, rv_hw.heartbeat_pin, rv_hw.heartbeat_active_low, on);
    }
}

/* the running watchdog: armed at the first tick (not earlier: boot
 * steps before the timer runs may take long with interrupts off), fed
 * once a second from hart 0's tick while the kernel moves (rv_stalled),
 * stopped by kernel.watchdog = 0 */
static int wdt_running;
static long wdt_fed;

static void watchdog_tick(long now)
{
    if (!rv_board_mapped || !rv_hw.wdt || !rv_hw.syscrg) return;
    long wdt = rv_device_va(RV_WDT_SLOT, rv_hw.wdt);
    if (watchdog_enabled && !wdt_running) {
        wdt_running = rv_watchdog_start(wdt, rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg));
        if (wdt_running) kprintf("watchdog: running, a reset after some two minutes without a tick\n");
        wdt_fed = now;
    } else if (!watchdog_enabled && wdt_running) {
        rv_watchdog_stop(wdt);
        wdt_running = 0;
        kprintf("watchdog: stopped (kernel.watchdog = 0)\n");
    } else if (wdt_running && now - wdt_fed >= 1000 && !rv_stalled(now)) {
        rv_watchdog_feed(wdt);
        wdt_fed = now;
    }
}

void arch_heartbeat_tick(long now, long load)
{
    if (rv_usb_tick()) tty_intr();
    if (rv_hw.heartbeat_gpio && heartbeat_enabled)
        heartbeat_write(rv_heartbeat_level(now, load));
    watchdog_tick(now);
    rv_thermal_tick(now);
}

void arch_heartbeat_set(void)
{
    rv_heartbeat_restart();
    if (!heartbeat_enabled) heartbeat_write(0);
}

static long parking, parked[NCPU];
void rv_irq_off(void);

/* Waiters check here before taking the kernel lock. They can be in
 * user mode, idle in WFI, or already trying to take the lock. */
void rv_park_check(long hart)
{
    if (!*(volatile long *)&parking || arch_cas(&parking, 0, 0) == hart + 1) return;
    rv_irq_off();
    arch_cas(&parked[hart], 0, 1);
    for (;;) wfi();
}

static void park_others(void)
{
    long hart = arch_hartid();
    arch_cas(&parking, 0, hart + 1);
    rv_park_check(hart);
    for (int h = 0; h < ncpu; h++)
        if (h != hart && cpus[h].online) arch_ipi(h);
    /* A late hart still sees the request on its next kernel entry. */
    long until = rv_time() + rv_hw.timebase / 10;
    for (int h = 0; h < ncpu; h++)
        while (h != hart && cpus[h].online && !arch_cas(&parked[h], 0, 0) && rv_time() < until) ;
}

void arch_halt(long code)
{
    if (!rv_board) { MMIO(R_POWER) = code; return; }
    rv_irq_off();
    park_others();
    heartbeat_write(0);
    uart_drain();
    long wdt = rv_hw.wdt ? rv_device_va(RV_WDT_SLOT, rv_hw.wdt) : 0;
    long crg = rv_hw.syscrg ? rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg) : 0;
    if (!rv_board_mapped) { wdt = rv_hw.wdt; crg = rv_hw.syscrg; }
    rv_system_reset(code, rv_hw.jh7110, wdt, crg, rv_hw.pmic_i2c);
    for (;;) wfi();
}

void rv_mem_reserve(void)
{
    if (rv_board) rv_fdt_reserve();
}

static int sbi_has(long ext)
{
    return rv_sbi_base(3, ext) > 0;
}

static int in_ram(long start, long size)
{
    return start >= rv_hw.ram && size > 0 && start - rv_hw.ram <= rv_hw.memsz &&
           size <= rv_hw.memsz - (start - rv_hw.ram);
}

/* Called by image.tas with paging and interrupts off. */
int rv_board_boot(long hart, const void *dtb, long linked_image)
{
    if (linked_image != (long)_text || rv_fdt_read(dtb, hart, (long)_text) < 0) return -1;
    rv_board = 1;
    rv_ram_base = rv_hw.ram;
    uart_init();
    if (!in_ram((long)_text, _end - _text)) panic("Image outside FDT memory");
    long bytes = 0;
    if (rv_hw.initrd || rv_hw.initrd_end) {
        if (rv_hw.initrd < rv_hw.ram || rv_hw.initrd_end <= rv_hw.initrd)
            panic("invalid FDT initrd");
        bytes = rv_hw.initrd_end - rv_hw.initrd;
        if (!in_ram(rv_hw.initrd, bytes) || bytes % PAGE ||
            (rv_hw.initrd < (long)_end && rv_hw.initrd_end > (long)_text))
            panic("invalid FDT initrd");
    }
    if (!sbi_has(SBI_IPI) || !sbi_has(SBI_HSM) || !sbi_has(SBI_RFENCE))
        rv_hw.nharts = 1;
    for (int h = 0; h < rv_hw.nharts; h++)
        if (!rv_hw.sstc[h] && !sbi_has(SBI_TIME)) panic("SBI TIME unavailable");
    long spec = rv_sbi_base(0, 0);
    if (spec < 0) panic("SBI BASE unavailable");
    bi.firmware = (spec >> 24) * 100 + (spec & 0xffffff);
    bi.magic = BI_MAGIC;
    bi.version = BI_VERSION;
    bi.size = sizeof(bi);
    bi.memsz = rv_hw.memsz;
    bi.nharts = rv_hw.nharts;
    bi.con_tty = 1;
    bi.timer = 1;
    bi.slot = -1;
    bi.bootfmt = BB_VERSION;
    bi.sbi = 1;
    if (rv_hw.args) safestrcpy(bi.args, (char *)rv_hw.args, sizeof(bi.args));
    rv_bootinfo = (long)&bi;
    rv_sbi_present = 1;
    started = rv_time();
    bi.disk_blocks = rv_sd_root(bi.args);
    if (bi.disk_blocks < 0) bi.disk_blocks = 0;   /* a root by name: rv_root_start, after memory */
    else if (!bi.disk_blocks) {
        if (!bytes) panic("missing FDT initrd");
        bi.disk_blocks = bytes / PAGE;
    }
    plic_init();
    if (rv_hw.heartbeat_gpio)
        kprintf("heartbeat: AON GPIO %lx pin %d, active %s\n", rv_hw.heartbeat_gpio,
                rv_hw.heartbeat_pin, rv_hw.heartbeat_active_low ? "low" : "high");
    else kprintf("heartbeat: no LED found\n");
    if (rv_hw.wdt && rv_hw.syscrg)
        kprintf("watchdog: JH7110 at %lx, runs from the first tick (kernel.watchdog)\n", rv_hw.wdt);
    else kprintf("watchdog: no usable watchdog found\n");
    if (rv_hw.pmic_i2c) kprintf("power: I2C5 clock and reset found in FDT\n");
    return 0;
}

/* The board's devices, started in this order at boot (main.c, before
 * the other harts): the SD root first, the USB host (pcie0) before the
 * M.2 slot (pcie1, whose scan attaches pci.c's drivers: NVMe), the
 * screen after the USB host it may share, the CPU clock before the
 * modules (PLL0 also feeds the gmac clock), then the thermal watch. A
 * device whose hardware is not there returns at once. */
static void sd_start(const char *a) { (void)a; rv_sd_start(); }
static void usb_start(const char *a) { rv_usb_start(a); }
static void m2_start(const char *a) { (void)a; rv_pci_init1(); }
static void thermal_start(const char *a) { (void)a; rv_thermal_start(); }

static void (*const board_devices[])(const char *) = {
    sd_start, usb_start, m2_start, rv_fb_start, rv_cpu_clock_start, thermal_start,
};

void rv_devices_start(const char *args)
{
    for (int i = 0; i < (int)(sizeof board_devices / sizeof board_devices[0]); i++) board_devices[i](args);
}

#endif

/* ---- /dev/gpio: the VisionFive 2's 40-pin header (jhgpio.c) ---- */
#include <sys/gpio.h>
#include "jhgpio.h"

static long gpio_va;
static unsigned int gpio_read(long off) { return rv_mmio_read(gpio_va + off); }
static void gpio_write(long off, unsigned int v) { rv_mmio_write(gpio_va + off, v); }
static struct jhgpio gpio = { gpio_read, gpio_write };

int arch_gpio_present(void) { return rv_board && rv_hw.jh7110 && rv_hw.sysgpio; }

/* the block mapped and its input side on: 0, else -ENXIO */
static int gpio_ready(void)
{
    if (!arch_gpio_present()) return -ENXIO;
    if (!gpio_va) {
        if (!(gpio_va = rv_io_va(rv_hw.sysgpio))) return -ENXIO;
        jhgpio_start(&gpio);
    }
    return 0;
}

long arch_gpio_ioctl(long req, long va)
{
    struct gpio_pin p;
    if (gpio_ready() < 0) return -ENXIO;
    if (copyin(cur, (char *)&p, va, sizeof p) < 0) return -EFAULT;
    int r;
    if (req == GPIO_GETPIN) r = jhgpio_get(&gpio, &p);
    else if (req == GPIO_CONFIG) r = jhgpio_config(&gpio, p.gpio, p.flags);
    else if (req == GPIO_SET) r = jhgpio_set(&gpio, p.gpio, p.value);
    else if (req == GPIO_NEXT) {
        long n = jhgpio_next(p.gpio);
        if (n < 0) return -EINVAL;
        p.gpio = n;
        r = jhgpio_get(&gpio, &p);
    } else return -EINVAL;
    if (r < 0) return -EINVAL;
    return copyout(cur, va, (char *)&p, sizeof p) < 0 ? -EFAULT : 0;
}

/* ---- /dev/i2c0 (the 40-pin header's I2C0, GPIO57/58) and /dev/i2c5
 * (the board's own: the PMIC at 0x36, the EEPROM at 0x50): dwi2c.c ---- */
#include <sys/i2c.h>
#include "dwi2c.h"

static long i2c_va[2];
static int i2c_cur;                     /* the bus the accessors reach (one call at a time: the big lock) */
static unsigned int i2c_read(long off) { return rv_mmio_read(i2c_va[i2c_cur] + off); }
static void i2c_write(long off, unsigned int v) { rv_mmio_write(i2c_va[i2c_cur] + off, v); }
static long i2c_us(void) { return rv_time() / (rv_hw.timebase / 1000000); }
static struct dwi2c i2cs[2] = { { i2c_read, i2c_write, i2c_us, -1 }, { i2c_read, i2c_write, i2c_us, -1 } };

static int i2c_index(long minor) { return minor == 0 ? 0 : minor == 5 ? 1 : -1; }

int arch_i2c_present(long minor)
{
    int k = i2c_index(minor);
    return k >= 0 && rv_board && rv_hw.jh7110 && rv_hw.syscrg && rv_hw.i2c[k].base;
}

/* the bus's clock on, out of reset, its pins its own (the header's
 * I2C0 takes GPIO57/58 from gpio(4)), the controller set up */
static int i2c_ready(int k)
{
    if (i2c_va[k]) return 0;
    struct rv_pinned *b = &rv_hw.i2c[k];
    long crg = rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg), va = rv_io_va(b->base);
    if (!crg || !va || !rv_crg_on(crg, b->clk, b->rst)) return -ENXIO;
    if (b->npins) {
        if (gpio_ready() < 0) return -ENXIO;
        for (int i = 0; i < b->npins; i++) jhgpio_pinmux(&gpio, b->pins[i], b->pad_set[i], b->pad_clear[i]);
    }
    i2c_va[k] = va;
    i2c_cur = k;
    if (dwi2c_init(&i2cs[k]) < 0) { i2c_va[k] = 0; return -EIO; }
    return 0;
}

long arch_i2c_ioctl(long minor, long req, long va)
{
    int k = i2c_index(minor);
    struct i2c_xfer x;
    static unsigned char wb[I2C_MAX], rb[I2C_MAX];
    if (!arch_i2c_present(minor)) return -ENXIO;
    if (req != I2C_XFER) return -EINVAL;
    if (copyin(cur, (char *)&x, va, sizeof x) < 0) return -EFAULT;
    if (x.addr < 0 || x.addr > 127 || x.wlen < 0 || x.rlen < 0 || x.wlen > I2C_MAX || x.rlen > I2C_MAX ||
        (!x.wlen && !x.rlen))
        return -EINVAL;
    /* the board's own bus is read only: at most a register's number
     * written, then a read (a write could change the CPU's voltage) */
    if (k == 1 && (!x.rlen || x.wlen > 1)) return -EPERM;
    if (x.wlen && copyin(cur, (char *)wb, x.wbuf, x.wlen) < 0) return -EFAULT;
    int r = i2c_ready(k);
    if (r < 0) return r;
    i2c_cur = k;
    r = dwi2c_xfer(&i2cs[k], (int)x.addr, wb, (int)x.wlen, rb, (int)x.rlen);
    if (r == -1) return -ENXIO;
    if (r == -2) return -EIO;
    if (r < 0) return -ETIMEDOUT;
    return x.rlen && copyout(cur, x.rbuf, (char *)rb, x.rlen) < 0 ? -EFAULT : 0;
}

/* ---- /dev/pwm (the header's PWM0 and PWM1: ptcpwm.c) and /dev/spi0
 * (the header's SPI0: pl022.c) ---- */
#include <sys/pwm.h>
#include <sys/spi.h>
#include "ptcpwm.h"
#include "pl022.h"

/* APB_BUS, the clock of the PWM and of SPI0 (through APB0): BUS_ROOT
 * (SYSCRG 5: the 24 MHz oscillator, or PLL2 with bit 24) / AXI_CFG0 (7)
 * / STG_AXIAHB (8) / APB_BUS (11), the dividers in bits 23-0 */
static unsigned long apb_rate(long crg)
{
    unsigned long r = rv_mmio_read(crg + 4 * 5) >> 24 & 1 ? (unsigned long)rv_jh7110_pll_rate(2) : 24000000UL;
    static const int div[3] = { 7, 8, 11 };
    for (int i = 0; i < 3; i++) {
        unsigned long d = rv_mmio_read(crg + 4L * div[i]) & 0xffffffU;
        r /= d ? d : 1;
    }
    return r;
}

/* a pinned device's clock on, out of reset, its pins its own; the pins
 * also read back through gpio(4) (input on) */
static long pinned_up(struct rv_pinned *b, unsigned long *rate, int skip_pin)
{
    long crg = rv_device_va(RV_SYSCRG_SLOT, rv_hw.syscrg), va = rv_io_va(b->base);
    if (!crg || !va || !rv_crg_on(crg, b->clk, b->rst) || gpio_ready() < 0) return 0;
    for (int i = 0; i < b->npins; i++)
        if ((long)(b->pins[i] & 0xffU) != skip_pin) jhgpio_pinmux(&gpio, b->pins[i], b->pad_set[i] | 1U, b->pad_clear[i] & ~1U);
    *rate = apb_rate(crg);
    return va;
}

static long pwm_va;
static unsigned long pwm_rate;
static unsigned int pwm_read(long off) { return rv_mmio_read(pwm_va + off); }
static void pwm_write(long off, unsigned int v) { rv_mmio_write(pwm_va + off, v); }
static struct ptcpwm pwm = { pwm_read, pwm_write };

int arch_pwm_present(void) { return rv_board && rv_hw.jh7110 && rv_hw.syscrg && rv_hw.pwm.base && rv_hw.sysgpio; }

long arch_pwm_ioctl(long req, long va)
{
    struct pwm_state st;
    if (!arch_pwm_present()) return -ENXIO;
    if (!pwm_va && !(pwm_va = pinned_up(&rv_hw.pwm, &pwm_rate, -1))) return -ENXIO;
    if (copyin(cur, (char *)&st, va, sizeof st) < 0) return -EFAULT;
    if (st.channel < 0 || st.channel >= PWM_CHANNELS) return -EINVAL;
    if (req == PWM_SET) {
        if (ptcpwm_set(&pwm, (int)st.channel, pwm_rate, st.period_ns, st.duty_ns, st.enabled != 0) < 0) return -EINVAL;
    } else if (req != PWM_GET) return -EINVAL;
    int on;
    ptcpwm_get(&pwm, (int)st.channel, pwm_rate, &st.period_ns, &st.duty_ns, &on);
    st.enabled = on;
    return copyout(cur, va, (char *)&st, sizeof st) < 0 ? -EFAULT : 0;
}

#define SPI0_CS 49                      /* the header's CE0, driven as a GPIO (see below) */
static long spi_va;
static unsigned long spi_rate;
static unsigned int spi_read(long off) { return rv_mmio_read(spi_va + off); }
static void spi_write(long off, unsigned int v) { rv_mmio_write(spi_va + off, v); }
static long spi_us(void) { return rv_time() / (rv_hw.timebase / 1000000); }
static struct pl022 spi = { spi_read, spi_write, spi_us };

int arch_spi_present(void) { return rv_board && rv_hw.jh7110 && rv_hw.syscrg && rv_hw.spi0.base && rv_hw.sysgpio; }

/* The chip select is a GPIO, low for a whole transfer: the PL022's own
 * frame signal goes high between bytes in SPI mode with CPHA 0, which
 * most devices take as the end of a command. */
long arch_spi_ioctl(long req, long va)
{
    struct spi_xfer x;
    static unsigned char tx[SPI_MAX], rx[SPI_MAX];
    if (!arch_spi_present()) return -ENXIO;
    if (req != SPI_XFER) return -EINVAL;
    if (copyin(cur, (char *)&x, va, sizeof x) < 0) return -EFAULT;
    if (x.mode < 0 || x.mode > 3 || x.speed_hz <= 0 || x.len < 1 || x.len > SPI_MAX) return -EINVAL;
    if (!spi_va) {
        if (!(spi_va = pinned_up(&rv_hw.spi0, &spi_rate, SPI0_CS))) return -ENXIO;
        jhgpio_set(&gpio, SPI0_CS, 1);
    }
    if (x.txbuf && copyin(cur, (char *)tx, x.txbuf, x.len) < 0) return -EFAULT;
    jhgpio_set(&gpio, SPI0_CS, 0);
    int r = pl022_xfer(&spi, spi_rate, (int)x.mode, x.speed_hz, x.txbuf ? tx : 0, rx, (int)x.len);
    jhgpio_set(&gpio, SPI0_CS, 1);
    if (r < 0) return r == -3 ? -ETIMEDOUT : -EINVAL;
    return x.rxbuf && copyout(cur, x.rxbuf, (char *)rx, x.len) < 0 ? -EFAULT : 0;
}
