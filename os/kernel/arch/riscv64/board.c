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
}

static void uart_receive(void)
{
    while (rx_tail - rx_head < UART_RXQ && (uart_read(UART_LSR) & LSR_RX)) {
        unsigned int c = uart_read(UART_DATA) & 255;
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
    rx_waiting = 1;
    return 0;
}

static volatile unsigned int *plic_reg(long off)
{
    return (volatile unsigned int *)((rv_board_mapped ? RV_PLIC_VA : rv_hw.plic) + off);
}

static long plic_context(void) { return 0x200000L + rv_hw.plic_context * 4096L; }

static void plic_init(void)
{
    int irq = rv_hw.uart_irq;
    if (rv_hw.plic_context >= 0 && irq > 0 && irq <= rv_hw.plic_sources &&
        rv_hw.plic_sources < 1024) {
        long enable = 0x2000L + rv_hw.plic_context * 128L;
        for (int i = 0; i <= rv_hw.plic_sources / 32; i++)
            *plic_reg(enable + 4 * i) = i == irq / 32 ? 1U << (irq % 32) : 0;
        *plic_reg(4 * irq) = 1;       /* UART priority */
        *plic_reg(plic_context()) = 0;
        rv_io_fence();
    } else rv_hw.plic_context = -1;
    uart_receive();
}

static int plic_enable(int irq, int on)
{
    if (rv_hw.plic_context < 0 || irq <= 0 || irq > rv_hw.plic_sources ||
        irq == rv_hw.uart_irq) return -ENODEV;
    long enable = 0x2000L + rv_hw.plic_context * 128L + 4 * (irq / 32);
    volatile unsigned int *reg = plic_reg(enable);
    unsigned int mask = 1U << (irq % 32);
    if (on) {
        *plic_reg(4 * irq) = 1;
        *reg |= mask;
    } else *reg &= ~mask;
    rv_io_fence();
    return 0;
}

int rv_gmac_irq_enable(int on) { return plic_enable(rv_hw.gmac_irq, on); }

int rv_sd_irq_enable(void)
{
    if (rv_hw.mmc_irq == rv_hw.gmac_irq) return -ENODEV;
    return plic_enable(rv_hw.mmc_irq, 1);
}

long rv_board_irq_pending(void)
{
    if (rv_hw.plic_context < 0) uart_receive();
    if (rx_waiting && rx_head != rx_tail) {
        rx_waiting = 0;
        return IRQ_CON;
    }
    if (rv_hw.plic_context < 0) return 0;
    if (!(rv_sip() & 512)) return 0;
    volatile unsigned int *claim = plic_reg(plic_context() + 4);
    unsigned int irq = *claim;
    if (!irq) return 0;
    rv_io_fence();
    if (irq == (unsigned int)rv_hw.uart_irq) {
        uart_receive();
        rx_waiting = 0;
    }
    else if (irq == (unsigned int)rv_hw.gmac_irq) irq_dispatch(IRQ_NET);
    else if (irq == (unsigned int)rv_hw.mmc_irq) rv_sd_irq();
    *claim = irq;
    rv_io_fence();
    return irq == (unsigned int)rv_hw.uart_irq ? IRQ_CON : 0;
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

long arch_disk_io(long op, long blk, void *buf)
{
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

long arch_disk_flush(void)
{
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
 * once a second from hart 0's tick, stopped by kernel.watchdog = 0 */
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
    } else if (wdt_running && now - wdt_fed >= 1000) {
        rv_watchdog_feed(wdt);
        wdt_fed = now;
    }
}

void arch_heartbeat_tick(long now, long load)
{
    if (rv_hw.heartbeat_gpio && heartbeat_enabled)
        heartbeat_write(rv_heartbeat_level(now, load));
    watchdog_tick(now);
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
    if (!bi.disk_blocks) {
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

#endif
