/* mdev.c - x86-64's devices (riscv64's machine.h maps its own):
 * the COM1 UART as the console, the CMOS clock, entropy, and the
 * root disk is disk.c's (virtio-blk or virtio-scsi). And what
 * the machine says about itself in /proc. */
#include "../../kernel.h"

#ifdef __x86_64__

long x_pit_counts(void);          /* mtrap.c: the PIT, for entropy */

/* ---- the UART (COM1, 0x3f8) ---- */
#define COM1 0x3F8
static int com_ready, com_present;

/* Is there a UART at all? A port with nothing behind it reads 0xff,
 * and 0xff in the line status says "data ready": a VM without a
 * serial port (Proxmox's default) fed the console an endless stream
 * of 0xff bytes, and the hart reading them kept the big kernel lock
 * for good, the boot stopping at "4 harts". A 16550 keeps what is
 * written to its scratch register; nothing does not. */
static int com_probe(void)
{
    if (x_inb(COM1 + 5) == 0xff) return 0;
    x_outb(COM1 + 7, 0x5a);
    if (x_inb(COM1 + 7) != 0x5a) return 0;
    x_outb(COM1 + 7, 0xa5);
    return x_inb(COM1 + 7) == 0xa5;
}

static void com_init(void)
{
    if (com_ready) return;
    com_ready = 1;
    com_present = com_probe();
    if (!com_present) return;
    x_outb(COM1 + 1, 0);                        /* IER: off while setting up */
    x_outb(COM1 + 3, 128);                      /* LCR: DLAB */
    x_outb(COM1 + 0, 1);                        /* divisor 1: 115200 */
    x_outb(COM1 + 1, 0);
    x_outb(COM1 + 3, 3);                        /* 8 bits, no parity, 1 stop */
    x_outb(COM1 + 2, 7);                        /* FIFO on, cleared */
    x_outb(COM1 + 4, 11);                       /* DTR, RTS, OUT2 (the IRQ gate) */
    x_outb(COM1 + 1, 1);                        /* IER: received data */
}

void x_cons_putc(long c)
{
    com_init();
    if (!com_present) return;
    for (long i = 0; i < 1000000; i++)
        if (x_inb(COM1 + 5) & 32) break;        /* THR empty */
    x_outb(COM1, c);
}

/* Received bytes wait here, not in the 16550's 16-byte FIFO: the tty
 * takes input only as a reader needs it (tty.c console_fill), so a line
 * pasted while the shell was busy overflowed the FIFO and lost its tail.
 * Every interrupt check (arch_irq_pending: IRQ4 wakes a CPU) and every
 * read drains the FIFO into this ring. */
#define COM_RING 4096
static unsigned char com_ring[COM_RING];
static long com_head, com_tail;                 /* taken at head, added at tail */

/* the bytes the FIFO had: how many came */
static int com_drain(void)
{
    int n = 0;
    for (int i = 0; i < 64 && (x_inb(COM1 + 5) & 1); i++, n++) {
        unsigned char c = (unsigned char)x_inb(COM1);
        if (com_tail - com_head < COM_RING) com_ring[com_tail++ % COM_RING] = c;
    }
    return n;
}

/* new input since the last check: the tty takes the ring when a reader
 * wants it, so bytes it is not ready for must not keep reporting input
 * (that was an endless IRQ_CON while a canonical line waited unread) */
int x_cons_ready(void)
{
    com_init();
    if (!com_present) return 0;
    return com_drain() > 0;
}

long x_cons_getc(void)
{
    com_init();
    if (!com_present) return 0;
    com_drain();
    return com_tail != com_head ? com_ring[com_head++ % COM_RING] : 0;
}

/* ---- the CMOS clock ---- */

static long cmos(long reg)
{
    x_outb(0x70, reg);
    return x_inb(0x71);
}

static long from_bcd(long v, int bcd) { return bcd ? (v & 15) + v / 16 * 10 : v; }

/* seconds since 1970 from the RTC, read twice until stable */
long x_epoch(void)
{
    long v[6] = { 0 }, w[6];
    static int days_in[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    /* seconds, minutes, hours, day of the month, month, year: register
     * 6 is the day of the week (read as the day, every boot fell back to
     * the 1st..7th of the month) */
    static int reg[6] = { 0, 2, 4, 7, 8, 9 };
    for (int tries = 0; tries < 100; tries++) {
        if (cmos(10) & 128) continue;           /* an update is running */
        for (int i = 0; i < 6; i++) v[i] = cmos(reg[i]);
        for (int i = 0; i < 6; i++) w[i] = cmos(reg[i]);
        int same = 1;
        for (int i = 0; i < 6; i++) if (v[i] != w[i]) same = 0;
        if (same) break;
    }
    int bcd = !(cmos(11) & 4), h24 = (cmos(11) & 2) != 0;
    long sec = from_bcd(v[0], bcd), min = from_bcd(v[1], bcd), hour = from_bcd(v[2] & 127, bcd);
    if (!h24 && v[2] & 128) hour = hour % 12 + 12;
    long day = from_bcd(v[3], bcd), mon = from_bcd(v[4], bcd), year = 2000 + from_bcd(v[5], bcd);
    if (mon < 1 || mon > 12 || day < 1 || day > 31 || year < 1970) return 0;
    long days = 0;
    for (long y = 1970; y < year; y++) days += y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) ? 366 : 365;
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    for (int m = 1; m < mon; m++) days += days_in[m - 1] + (m == 2 && leap ? 1 : 0);
    return (days + day - 1) * 86400 + hour * 3600 + min * 60 + sec;
}

/* set the RTC to t seconds since 1970 (its own format, BCD or binary,
 * 12 or 24 hours), the update cycle held off while it is written */
void x_set_epoch(long t)
{
    static int days_in[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (t < 0) return;
    long sec = t % 60, min = t / 60 % 60, hour = t / 3600 % 24, days = t / 86400, year = 1970, mon = 1;
    for (;;) {
        long n = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0) ? 366 : 365;
        if (days < n) break;
        days -= n;
        year++;
    }
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    while (days >= days_in[mon - 1] + (mon == 2 && leap ? 1 : 0)) { days -= days_in[mon - 1] + (mon == 2 && leap ? 1 : 0); mon++; }
    if (year < 2000 || year > 2099) return;
    long b = cmos(11);
    int bcd = !(b & 4), h24 = (b & 2) != 0;
    long v[6] = { sec, min, hour, days + 1, mon, year - 2000 };
    long h = hour;
    if (!h24) { h = hour % 12 == 0 ? 12 : hour % 12; }
    v[2] = h;
    for (int i = 0; i < 6; i++) if (bcd) v[i] = v[i] / 10 * 16 + v[i] % 10;
    if (!h24 && hour >= 12) v[2] |= 128;
    x_outb(0x70, 11);
    x_outb(0x71, b | 128);                  /* SET: the clock stops updating */
    static int reg[6] = { 0, 2, 4, 7, 8, 9 };
    for (int i = 0; i < 6; i++) { x_outb(0x70, reg[i]); x_outb(0x71, v[i]); }
    x_outb(0x70, 11);
    x_outb(0x71, b & ~128);
}

/* ---- entropy: RDRAND where the CPU has it, else the clock's bits
 * stirred around ---- */
static long ent_state;

long x_entropy(void)
{
    static long have_rdrand = -1;
    if (have_rdrand < 0) have_rdrand = x_cpuid1() / 1073741824 % 2;   /* leaf 1 ecx bit 30 */
    if (have_rdrand) {
        long ok = 0, v = x_rdrand(&ok);
        if (ok) return v;
    }
    ent_state = ent_state * 6364136223846793005L + x_rdtsc() + x_pit_counts() + 1442695040888963407L;
    return ent_state ^ ent_state / 4294967296L;
}

/* ---- /proc ---- */

static void ci(char *k, char *v) { procfs_key(k); procfs_put(v); procfs_put("\n"); }

void arch_cpuinfo(int part)
{
    if (part == 0) {
        ci("vendor_id", "pc");
        ci("model name", CPU_MODEL);
        ci("isa", "x86-64 sse2");
        ci("mmu", "4-level paging");
        procfs_key("memory"); procfs_putn(bootinfo_memsz()); procfs_put(" bytes\n");
        procfs_key("page size"); procfs_putn(PAGE); procfs_put(" bytes\n");
        return;
    }
    /* what the machine does, then what the CPU offers beyond the
     * baseline (<cpuid.h>'s bits, by their usual names): a qemu64
     * shows none of the second group */
    procfs_key("flags");
    procfs_put("mmu paging umode hlt timer-irq console-irq virtio-blk");
    {
        unsigned r[4];
        long max;
        x_cpuid(0, 0, r);
        max = r[0];
        if (max >= 1) {
            x_cpuid(1, 0, r);
            if ((r[2] >> 1) & 1) procfs_put(" pclmulqdq");
            if ((r[2] >> 9) & 1) procfs_put(" ssse3");
            if ((r[2] >> 25) & 1) procfs_put(" aes");
            if ((r[2] >> 30) & 1) procfs_put(" rdrand");
        }
        if (max >= 7) {
            x_cpuid(7, 0, r);
            if ((r[1] >> 8) & 1) procfs_put(" bmi2");
            if ((r[1] >> 19) & 1) procfs_put(" adx");
            if ((r[1] >> 29) & 1) procfs_put(" sha_ni");
        }
    }
    procfs_put("\n");
}

void arch_meminfo(void) { procfs_put("(B = bytes)\n"); }

#endif
