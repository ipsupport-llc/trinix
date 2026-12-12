/* main.c - trinix kernel start-up, console output, small helpers. */
#include "kernel.h"
#include "vport.h"
#include <limits.h>
#include "version.h"            /* TRINIX_RELEASE: os/release */

extern char _end[];

void kputc(int c) { arch_cons_putc(c); }

/* ---- the kernel log: a ring of the last KLOG characters kprintf wrote,
 * each line stamped with the uptime ([   12.345] ), read through
 * /proc/kmsg (dmesg). sysctl kernel.printk_console = 0 keeps kernel
 * messages off the console (they are still logged). */
#define KLOG 13122
static char klog[KLOG];
static long klog_n;                    /* characters ever logged */
static int klog_bol = 1, in_kprintf;
int printk_console = 1;

static void klog_raw(int c) { klog[klog_n % KLOG] = (char)c; klog_n++; }

void klog_putc(int c)
{
    if (klog_bol) {
        long ms = clock_ms(), v = ms / 1000;
        char t[16];
        int i = 0;
        do { t[i++] = (char)('0' + v % 10); v = v / 10; } while (v);
        klog_raw('[');
        for (int k = i; k < 5; k++) klog_raw(' ');
        while (i > 0) klog_raw(t[--i]);
        klog_raw('.');
        klog_raw('0' + ms / 100 % 10);
        klog_raw('0' + ms / 10 % 10);
        klog_raw('0' + ms % 10);
        klog_raw(']');
        klog_raw(' ');
        klog_bol = 0;
    }
    klog_raw(c);
    if (c == '\n') klog_bol = 1;
}

void klog_clear(void) { klog_n = 0; klog_bol = 1; }
long klog_len(void) { return klog_n < KLOG ? klog_n : KLOG; }

/* the i-th oldest logged character */
int klog_at(long i)
{
    long start = klog_n < KLOG ? 0 : klog_n - KLOG;
    return klog[(start + i) % KLOG];
}

/* a line from user space (syslog) */
void klog_user(char *s, long n)
{
    for (long i = 0; i < n; i++) klog_putc(s[i]);
    if (n > 0 && s[n - 1] != '\n') klog_putc('\n');
}

static void kout(int c)
{
    if (in_kprintf) klog_putc(c);
    if (!in_kprintf || printk_console) {
        kputc(c);
        if (in_kprintf) vt_klog(c);   /* the kernel's messages on the screen's first terminal */
    }
}

static void kputs(char *s) { while (*s) kout(*s++); }

static void kputnum(long v, int base, int width, int zero)
{
    char buf[40];
    int i = 0, neg = v < 0;
    if (neg) v = -v;
    do {
        int d = (int)(v % base);
        buf[i++] = d < 10 ? '0' + d : 'a' + d - 10;
        v = v / base;
    } while (v);
    if (neg) buf[i++] = '-';
    while (i < width) { kout(zero ? '0' : ' '); width--; }
    while (i > 0) kout(buf[--i]);
}

/* %d %x read an int, %ld %lx a long; %s %c %%; a width, 0 to pad
 * with zeros. clang checks the callers (kernel.h's format attribute) */
void kprintf(char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    in_kprintf = 1;
    for (; *fmt; fmt++) {
        if (*fmt != '%') { kout(*fmt); continue; }
        fmt++;
        int zero = 0, width = 0;
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + *fmt - '0'; fmt++; }
        int lng = *fmt == 'l';
        if (lng) fmt++;
        switch (*fmt) {
        case 'd': kputnum(lng ? va_arg(ap, long) : va_arg(ap, int), 10, width, zero); break;
        case 'x': kputnum(lng ? va_arg(ap, long) : va_arg(ap, int), 16, width, zero); break;
        case 's': { char *s = va_arg(ap, char *); kputs(s ? s : "(null)"); break; }
        case 'c': kout(va_arg(ap, int)); break;
        case '%': kout('%'); break;
        default: kout('%'); kout(*fmt); break;
        }
    }
    va_end(ap);
    in_kprintf = 0;
}

/* kernel.panic, as Linux's: N > 0 reboots N seconds after a panic, 0
 * stops. An unattended board reboots by default (and so falls back to its
 * previous kernel when a new one cannot start: bootfat(8)); the emulator
 * stops, to print registers and a backtrace. */
long panic_reboot = -1;

void panic(char *msg)
{
    printk_console = 1;
    kprintf("\ntrinix panic: %s\n", msg);
    if (cur && cur->pid)
        kprintf("  in process %d (%s), uptime %ld ms\n", cur->pid, cur->name, clock_ms());
    panic_halt(99);                 /* the emulator prints registers and a backtrace */
}

/* the end of a panic or a kernel trap: a reboot after kernel.panic
 * seconds, or the stop code */
void panic_halt(long code)
{
    long secs = panic_reboot >= 0 ? panic_reboot : arch_panic_reboot();
    if (secs > 0) {
        kprintf("trinix: rebooting in %ld s\n", secs);
        long until = arch_clock_ms() + secs * 1000;
        while (arch_clock_ms() < until) ;
        arch_halt(254);
    }
    arch_halt(code);
}

long kstrlen(char *s) { long n = 0; while (s[n]) n++; return n; }

int kstrcmp(char *a, char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a - *b;
}

void kmemcpy(void *to, void *from, long n)
{
#ifdef __x86_64__
    if (n > 0) x_movsb(to, from, n);    /* REP MOVSB: cache lines a step */
    return;
#endif
    char *dst = to, *src = from;
#if defined(__riscv) || defined(__x86_64__)
    /* a byte machine (little endian), source and destination aligned
     * differently (a packet's payload into a socket's ring): the
     * destination is aligned and each word is put together from the two
     * aligned source words it spans, so no load is unaligned and none
     * leaves the source's last word. Byte by byte, a segment's copy was
     * a large part of TCP's receive path on the VisionFive 2. */
    long off = (long)src % 8;
    if (n >= 32 && off != (long)dst % 8) {
        while ((long)dst % 8) { *dst++ = *src++; n--; }
        off = (long)src % 8;
        const unsigned long *s = (const unsigned long *)(src - off);
        unsigned long *d = (unsigned long *)dst, lo = *s++;
        int sh = (int)off * 8;
        long words = (n - (8 - off)) / 8;        /* the last needs a word beyond src's end: bytes after */
#if defined(__riscv) && !defined(__trinix_archcheck__)
        rv_copy_shift(d, s, words, sh, lo);       /* entry.tas: the same, loads ahead of stores */
        d += words;
#else
        for (long k = 0; k < words; k++) {
            unsigned long hi = *s++;
            *d++ = (lo >> sh) | (hi << (64 - sh));
            lo = hi;
        }
#endif
        dst = (char *)d;
        src += words * 8;
        n -= words * 8;
    }
#endif
    /* words when both sides are aligned: WORD times fewer loads */
    if ((long)dst % WORD == 0 && (long)src % WORD == 0) {
#if defined(__riscv) && !defined(__trinix_archcheck__)
        if (n >= 64) {                            /* entry.tas: eight loads, then eight stores */
            rv_copy64(dst, src, n / 64);
            dst += n / 64 * 64;
            src += n / 64 * 64;
            n %= 64;
        }
#endif
        long *d = (long *)dst, *s = (long *)src;
        while (n >= WORD) { *d++ = *s++; n -= WORD; }
        dst = (char *)d;
        src = (char *)s;
    }
    while (n-- > 0) *dst++ = *src++;
}

void kmemset(void *to, int v, long n)
{
#ifdef __x86_64__
    if (n > 0) x_stosb(to, v, n);       /* REP STOSB */
    return;
#endif
    char *dst = to;
    if (v == 0 && (long)dst % WORD == 0) {
        long *d = (long *)dst;
        while (n >= WORD) { *d++ = 0; n -= WORD; }
        dst = (char *)d;
    }
    while (n-- > 0) *dst++ = v;
}

void safestrcpy(char *dst, char *src, long n)
{
    while (n > 1 && *src) { *dst++ = *src++; n--; }
    *dst = 0;
}

long clock_ms(void) { return arch_clock_ms(); }
/* Realtime is an epoch timestamp anchored to the monotonic clock.
 * Readers hold the BKL or (BPF) the network lock. Writers hold both. */
static long wall_sec, wall_nsec, wall_ms;
long wallclock;                       /* the machine supplied wall time at boot */
long rtc_offset;                      /* seconds the machine's clock is ahead of UTC (an RTC kept in local time) */

/* the wall clock now, seconds since 1970 UTC (realtime's) */
static long wall_now(void) { return wall_sec + (clock_ms() - wall_ms + wall_nsec / 1000000) / 1000; }

/* the machine's clock (x86's RTC) to the wall clock: when the time is
 * set (date, ntpdate) and at shutdown, so a reboot starts from it */
void rtc_sync(void) { if (wallclock) arch_set_epoch(wall_now() + rtc_offset); }

/* kernel.rtc_offset: the RTC keeps UTC + off (rc.conf rtc_offset); the
 * wall time read from it at boot moves by the change */
void rtc_set_offset(long off)
{
    net_config();
    if (wallclock) wall_sec -= off - rtc_offset;
    net_unlock();
    rtc_offset = off;
}

static void realtime(long *ts)
{
    long elapsed = clock_ms() - wall_ms;
    ts[1] = wall_nsec + elapsed % 1000 * 1000000;
    long advance = elapsed / 1000 + ts[1] / 1000000000;
    ts[1] %= 1000000000;
    if (wall_sec > LONG_MAX - advance) {
        ts[0] = LONG_MAX;
        ts[1] = 999999999;
    } else ts[0] = wall_sec + advance;
}

void realtime_usec(long *sec, long *usec)
{
    long ts[2];
    realtime(ts);
    *sec = ts[0];
    *usec = ts[1] / 1000;
}

long epoch(void)
{
    long ts[2];
    realtime(ts);
    return ts[0];
}

long sys_realtime(long set, long addr, long usec)
{
    long ts[2];
    if (set && (cur->uid || jailed())) return -EPERM;
    if (!addr) return -EFAULT;
    if (!set) {
        realtime(ts);
        return copyout(cur, addr, (char *)ts, sizeof ts) < 0 ? -EFAULT : 0;
    }
    if (copyin(cur, (char *)ts, addr, sizeof ts) < 0) return -EFAULT;
    if (ts[1] < 0 || ts[1] >= (usec ? 1000000 : 1000000000)) return -EINVAL;
    net_config();
    wall_ms = clock_ms();
    wall_sec = ts[0];
    wall_nsec = usec ? ts[1] * 1000 : ts[1];
    net_unlock();
    rtc_sync();                         /* the RTC too, so a reboot keeps it */
    return 0;
}

/* the classic delay-loop calibration: count empty loops for 100 ms */
static void calibrate(void)
{
    long t0 = clock_ms(), loops = 0;
    while (clock_ms() == t0) ;
    t0 = clock_ms();
    while (clock_ms() - t0 < 100) {
        for (int i = 0; i < 100; i++) ;
        loops++;
    }
    kst.lpj = loops * 100 / 10;        /* inner iterations per 10 ms tick */
    kst.bogo_x100 = loops / 5;         /* 2 x iterations per second / 10^6 */
    kprintf("  calibrating delay loop... %ld.%02ld BogoMIPS (lpj=%ld)\n",
            kst.bogo_x100 / 100, kst.bogo_x100 % 100, kst.lpj);
}

/* the boot logo: Pascal's triangle mod 3 written in balanced trits
 * (1 = +, 2 = −, 0 = 0), which is a ternary Sierpinski triangle. It goes
 * to the console only (kputc), not into the kernel log. */
static void cputs(char *s) { while (*s) kputc(*s++); }   /* console only */

static void logo(void)
{
    static char *text[9] = { 0, 0, 0, "\033[1mtrinix\033[0m", OS_KIND,
                             "IPSupport LLC", 0, 0, 0 };
    int row[9];
    kputc('\n');
    for (int n = 0; n < 9; n++) {
        for (int k = n; k > 0; k--) row[k] = (row[k] + row[k - 1]) % 3;   /* C(n, k) mod 3 */
        row[0] = 1;
        row[n] = 1;
        for (int i = 0; i < 12 - n; i++) kputc(' ');
        for (int k = 0; k <= n; k++) {
            if (k) kputc(' ');
            cputs(row[k] == 1 ? "\033[1;36m+" : row[k] == 2 ? "\033[1;35m−" : "\033[2m0");
            cputs("\033[0m");
        }
        if (text[n]) { for (int i = 0; i < 21 - n; i++) kputc(' '); cputs(text[n]); }   /* one column */
        kputc('\n');
    }
    kputc('\n');
}

void kmain(void)
{
    bkl_lock();                       /* dropped by smp_exit on the way to user mode */
    bootinfo_init();                  /* out of page 0 before memory is handed out */
    wall_sec = arch_epoch();            /* zero on boards without a wall clock */
    wall_ms = clock_ms();
    wallclock = wall_sec != 0;
    smp_init();                       /* the harts bootinfo counted */
    logo();
    kprintf("trinix " TRINIX_RELEASE " - " OS_BANNER "\n");
    bootinfo_log();
    mem_init(V2P(_end));
    kprintf("  %ld frames, %ld free (page = %d " UNITS ")\n", nframes, frames_free(), PAGE);
    calibrate();
    kst.boot_epoch = epoch();
    proc_init();                      /* cur = the idle context (uid 0) before any lookup */
#if defined(__riscv) && !defined(__trinix_archcheck__)
    rv_root_start();                  /* root=nvme0n1p2: its controller before the file system */
#endif
    fs_init();
    procfs_init();
    tty_init();
    random_init();
    net_init();                       /* lo; the rest of the network is modules */
    if (panic_reboot < 0) panic_reboot = arch_panic_reboot();   /* the board is known by now */
    user_init();
#if defined(__riscv) && !defined(__trinix_archcheck__)
    char bootargs[128];
    bootinfo_args(bootargs, sizeof bootargs);
    rv_devices_start(bootargs);       /* board.c: its table says what starts, in which order */
#endif
#if defined(__x86_64__) && !defined(__trinix_archcheck__)
    vport_init();
    balloon_init();
    x_screen_start();                 /* the VGA text screen, its PS/2 keyboard */
#endif
    smp_start();
    arch_timer_start(TICK_MS);
    scheduler();
}
