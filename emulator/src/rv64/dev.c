/* dev.c - the RV64 machine's devices: the CLINT (msip and mtimecmp
 * for every hart, mtime) and Sstc's stimecmp, trivm's device registers
 * in an MMIO window (register -k of docs/ISA.md at DEV_BASE + 8k), the
 * console, the disk, WFI, and the host calls of bare programs.
 * The map is docs/ISA-RV64.md "Devices". The shared devices are used
 * under m->dev; device IRQs go to hart 0, as trivm's do. */
#include "rv64.h"
#include "../disk.h"
#include "../slirp/nic.h"
#include <stdlib.h>

uint32_t entropy32(void);                /* ../trivm/dev.c */
extern const char *boot_args;

/* ---------- time ---------- */

/* the machine's clock (mtime, CLOCK) starts again at each boot, a
 * reboot included: the kernel's uptime is its own, not the emulator's */
static double t0 = -1;

static double now_ms(void)
{
    double t = host_now_ms();
    if (t0 < 0) t0 = t;
    return t - t0;
}

void rv_clock_boot(void) { t0 = host_now_ms(); }

uint64_t rv_mtime(void) { return (uint64_t)(now_ms() * (MTIME_HZ / 1000)); }

/* ---------- console: bytes ---------- */

static unsigned char cq[512];
static int cq_h, cq_t, con_eof, con_raw;
/* the console's IRQ and a guest that looks before it acknowledges: con_seq
 * counts what stdin brought (input or its end), con_seen is its value when
 * the guest last read CON_STAT or CON_IN, con_looked says it did since its
 * last IACK. An IACK after a look keeps the IRQ when something came after
 * that look (else what came between a handler's CON_STAT and its IACK
 * left no IRQ, and a WFI then nothing to wake it); an IACK without a look
 * (a guest that does not read the console) clears it, as always. */
static unsigned con_seq, con_seen;
static int con_looked;
static double con_last;

void rv_con_init(int raw) { con_raw = raw; host_con_init(); }

/* take what stdin has without blocking; returns the bytes taken */
static int con_fill(void)
{
    int got = 0;
    while (!con_eof && (cq_t + 1) % 512 != cq_h) {
        unsigned char b[64];
        int room = (cq_h - cq_t - 1 + 512) % 512;
        long n = host_con_read(b, room < 64 ? room : 64);
        if (n < 0) break;                       /* nothing now */
        if (n == 0) { con_eof = 1; got++; con_seq++; break; }
        for (long i = 0; i < n; i++) {
            if (b[i] == 0x1d && con_raw) {          /* Ctrl-]: power off */
                fprintf(stderr, "\r\n[trivm: quit]\r\n");
                exit(0);
            }
            cq[cq_t] = b[i];
            cq_t = (cq_t + 1) % 512;
        }
        got += (int)n;
        con_seq++;
    }
    return got;
}

static int64_t con_in(void)
{
    con_fill();
    con_seen = con_seq;
    con_looked = 1;
    if (cq_h != cq_t) { int c = cq[cq_h]; cq_h = (cq_h + 1) % 512; return c; }
    return con_eof ? -1 : 0;
}

/* a newline goes out as CR LF to a terminal, unless the guest set
 * CON_MODE to 0 (as on trivm, ../trivm/dev.c) */
static void con_out(Machine *m, uint64_t v)
{
    if ((v & 255) == '\n' && !m->con_lf && host_out_cr()) putchar('\r');
    putchar((int)(v & 255));
    fflush(stdout);
}

static int con_size(int cols)
{
    int r, c;
    if (host_term_size(&r, &c)) return cols ? c : r;
    return cols ? 80 : 24;
}

/* ---------- disk: DISK_SECT bytes a command ---------- */

static void blk_cmd(RV *rv, int64_t cmd)
{
    Machine *m = rv->m;
    if (cmd == 0) {                             /* flush: the image onto the host's disk (../disk.c) */
        rv->blk_stat = disk_flush(m->disk, "guest");
        return;
    }
    uint8_t *p = rv_ram(rv, rv->blk_buf, DISK_SECT);
    rv->blk_stat = -1;
    if (!m->disk || !p || rv->blk_sect >= m->disk_sects) return;
    if (fseeko(m->disk, (off_t)(rv->blk_sect * DISK_SECT), SEEK_SET)) return;
    if (cmd < 0) disk_written();
    if (cmd > 0 ? fread(p, DISK_SECT, 1, m->disk) != 1
                : fwrite(p, DISK_SECT, 1, m->disk) != 1 || fflush(m->disk)) return;
    rv->blk_stat = 0;
}

/* the hart a CLINT offset names: msip at 4h, mtimecmp at 0x4000 + 8h */
static RV *clint_hart(RV *rv, uint64_t o, uint64_t base, int stride)
{
    uint64_t h = (o - base) / (uint64_t)stride;
    return h < (uint64_t)rv->m->nharts ? rv->m->hart[h] : NULL;
}

/* end a WFI on rv (another hart set its msip, or the machine stops) */
void rv_hart_wake(RV *rv)
{
    host_ping(rv->wake[1]);
}

/* ---------- the MMIO window ---------- */

int rv_mmio_read(RV *rv, uint64_t pa, int size, uint64_t *v)
{
    if (pa - CLINT_BASE < CLINT_SIZE) {
        uint64_t o = pa - CLINT_BASE, r;
        RV *h;
        if (o < 0x4000 && (h = clint_hart(rv, o & ~3ULL, 0, 4))) {   /* 4-byte registers */
            *v = __atomic_load_n(&h->msip, __ATOMIC_ACQUIRE);
            return 0;
        } else if (o >= 0x4000 && o < 0xbff8 && (h = clint_hart(rv, o & ~7ULL, 0x4000, 8))) r = h->mtimecmp;
        else if ((o & ~7ULL) == 0xbff8) r = rv_mtime();
        else return -1;
        *v = size == 8 ? r : (r >> (8 * (o & 4))) & 0xffffffffULL;
        return 0;
    }
    if (pa - DEV_BASE >= DEV_SIZE || (pa & 7)) return -1;
    int64_t r = 0;
    Machine *m = rv->m;
    pthread_mutex_lock(&m->dev);
    switch ((pa - DEV_BASE) / 8) {
    case 2:  con_fill(); r = cq_h != cq_t ? 1 : con_eof ? -1 : 0;           /* CON_STAT */
             con_seen = con_seq;
             con_looked = 1;
             break;
    case 3:  r = con_in(); break;                                          /* CON_IN */
    case 4:  r = con_size(0); break;                                       /* CON_ROWS */
    case 5:  r = con_size(1); break;                                       /* CON_COLS */
    case 6:  r = host_in_tty(); break;                                     /* CON_TTY */
    case 11: r = (int64_t)rv->blk_sect; break;
    case 12: r = (int64_t)rv->blk_buf; break;
    case 13: r = rv->blk_stat; break;
    case 14: r = (int64_t)m->disk_sects; break;
    case 21: r = rv->hartid ? 0 : m->irq_con ? 2 : m->irq_net ? 4 : m->irq_power ? 5 : 0; break;               /* IPEND */
    case 30: r = (int64_t)rv->ramsz; break;                                /* MEMSZ */
    case 52: r = rv->hartid; break;                                        /* HARTID */
    case 53: r = m->nharts; break;                                         /* NHARTS */
    case 61: r = (int64_t)now_ms(); break;                                 /* CLOCK */
    case 62: r = (int64_t)time(NULL); break;                               /* RTC */
    case 63: r = (int64_t)(rv->steps / 1000); break;                       /* INSTRET */
    case 65: r = (int64_t)rv->wait_ms; break;                              /* IDLEMS */
    case 66: {                                                             /* HOSTINFO */
        const char *d = host_desc();
        r = m->host_idx < strlen(d) ? (unsigned char)d[m->host_idx++] : 0;
        break;
    }
    case 67:                                                               /* BOOTARGS */
        r = m->boot_idx < strlen(boot_args) ? (unsigned char)boot_args[m->boot_idx++] : 0;
        break;
    case 68: r = entropy32(); break;                                       /* ENTROPY */
    default: {
        int reg = (int)((pa - DEV_BASE) / 8);
        if (reg >= NIC_MACLO && reg <= NIC_STAT) r = (int64_t)nic_read(m->net, reg);
        break;
    }
    }
    pthread_mutex_unlock(&m->dev);
    *v = (uint64_t)r;
    (void)size;
    return 0;
}

int rv_mmio_write(RV *rv, uint64_t pa, int size, uint64_t v)
{
    if (pa - CLINT_BASE < CLINT_SIZE) {
        uint64_t o = pa - CLINT_BASE;
        RV *h;
        if (o < 0x4000 && (h = clint_hart(rv, o & ~3ULL, 0, 4))) {
            __atomic_store_n(&h->msip, v & 1, __ATOMIC_RELEASE);     /* an IPI to hart h: */
            if (h != rv) rv_hart_wake(h);       /* seen at its next poll, or ends its WFI */
        } else if (o >= 0x4000 && o < 0xbff8 && (h = clint_hart(rv, o & ~7ULL, 0x4000, 8))) {
            if (size == 8) h->mtimecmp = v;
            else {
                int sh = (int)(8 * (o & 4));
                h->mtimecmp = (h->mtimecmp & ~(0xffffffffULL << sh)) | ((v & 0xffffffffULL) << sh);
            }
            if (h != rv) rv_hart_wake(h);
        } else if ((o & ~7ULL) != 0xbff8) return -1;   /* mtime follows the host clock */
        rv->countdown = 1;
        rv_poll(rv);
        return 0;
    }
    if (pa - DEV_BASE >= DEV_SIZE || (pa & 7)) return -1;
    Machine *m = rv->m;
    int poll_after = 0;
    pthread_mutex_lock(&m->dev);
    switch ((pa - DEV_BASE) / 8) {
    case 1:  con_out(m, v); break;                                         /* CON_OUT */
    case 7:  m->con_lf = v == 0; break;                                    /* CON_MODE */
    case 10: blk_cmd(rv, (int64_t)v); break;                               /* BLK_CMD */
    case 11: rv->blk_sect = v; break;
    case 12: rv->blk_buf = v; break;
    case 22:                                                             /* IACK */
        if (v == 2) {                   /* see con_seq above */
            m->irq_con = con_looked && con_seq != con_seen;
            con_looked = 0;
        }
        if (v == 4) m->irq_net = 0;
        if (v == 5) m->irq_power = 0;
        poll_after = 1;
        break;
    case 66: m->host_idx = v; break;
    case 67: m->boot_idx = v; break;
    case 90:                                                               /* POWER */
        m->reboot = v == 254;
        rv_stop(rv, (int)(v & 255));
        break;
    default: {
        int reg = (int)((pa - DEV_BASE) / 8);
        if (reg >= NIC_MACLO && reg <= NIC_STAT) nic_write(m->net, reg, v, 1);
        break;
    }
    }
    pthread_mutex_unlock(&m->dev);
    if (poll_after) rv_poll(rv);
    return 0;
}

/* ---------- interrupts, WFI ---------- */

void rv_poll(RV *rv)
{
    Machine *m = rv->m;
    uint64_t t = rv_mtime(), hw = 0;
    if (t >= rv->mtimecmp) hw |= 1ULL << IRQ_MTI;
    if ((rv->menvcfg >> 63) && t >= rv->stimecmp) hw |= 1ULL << IRQ_STI;
    if (__atomic_load_n(&rv->msip, __ATOMIC_ACQUIRE)) hw |= 1ULL << IRQ_MSI;
    if (rv->hartid == 0) {                    /* the device IRQs are hart 0's */
        double ms = (double)t / (MTIME_HZ / 1000);
        pthread_mutex_lock(&m->dev);
        if (ms - con_last >= 1) {             /* stdin at most once a millisecond */
            con_last = ms;
            if (con_fill() > 0) m->irq_con = 1;
        }
        if (nic_poll(m->net)) m->irq_net = 1;
        if (host_take_power()) m->irq_power = 1;
        if (m->irq_con || m->irq_net || m->irq_power) hw |= 1ULL << IRQ_SEI;
        pthread_mutex_unlock(&m->dev);
    }
    rv->mip_hw = hw;
}

/* sleep until an interrupt is pending in mie (the global enables do
 * not matter) */
void rv_wfi(RV *rv)
{
    for (;;) {
        rv_poll(rv);
        rv->countdown = 1;
        if (rv_mip(rv) & rv->mie) return;
        double wait = 250, now = now_ms();
        int armed = 0;
        if ((rv->mie >> IRQ_MTI & 1) && rv->mtimecmp != ~0ULL) {
            double w = (double)rv->mtimecmp / (MTIME_HZ / 1000) - now;
            if (w < wait) wait = w;
            armed = 1;
        }
        if ((rv->mie >> IRQ_STI & 1) && (rv->menvcfg >> 63) && rv->stimecmp != ~0ULL) {
            double w = (double)rv->stimecmp / (MTIME_HZ / 1000) - now;
            if (w < wait) wait = w;
            armed = 1;
        }
        int dev = rv->hartid == 0 && (rv->mie >> IRQ_SEI & 1);
        int con = dev && !con_eof;
        int netfd = dev ? nic_fd(rv->m->net) : -1;
        int ipi = rv->m->nharts > 1 && (rv->mie >> IRQ_MSI & 1);    /* another hart's msip */
        if (!armed && !con && netfd < 0 && !ipi) {
            fprintf(stderr, "\n[wfi: nothing can wake the machine]\n");
            rv_stop(rv, 71);
            return;
        }
        if (!rv_running(rv)) return;
        if (wait < 0) wait = 0;
        struct pollfd p[3] = { { con ? host_con_fd() : -1, POLLIN, 0 },
                               { netfd, POLLIN, 0 },
                               { rv->wake[0], POLLIN, 0 } };
        host_poll(p, 3, (int)wait + 1);
        if (p[2].revents) host_drain(rv->wake[0]);
        rv->wait_ms += now_ms() - now;
        if (rv->hartid == 0) con_last = -1e9;
    }
}

/* ---------- host calls: ECALL from M mode, a7 = Linux number ---------- */

void rv_hostcall(RV *rv)
{
    uint64_t *x = rv->x, n = x[17], a0 = x[10], buf = x[11], len = x[12];
    int64_t r = -38;                                       /* ENOSYS */
    uint8_t *p = len ? rv_ram(rv, buf, len) : rv->ram;
    if (n == 93) { rv->x[10] = a0; rv_stop(rv, (int)(a0 & 255)); return; }
    if (n == 64 || n == 63) {
        if (!p || len > 0x7fffffff) r = -14;               /* EFAULT */
        else if (n == 64 && (a0 == 1 || a0 == 2)) {
            FILE *f = a0 == 1 ? stdout : stderr;
            if (host_out_cr()) {                           /* the terminal's own LF -> CR LF is off (host.h) */
                uint64_t i = 0, k;
                while (i < len) {
                    for (k = i; k < len && p[k] != '\n'; k++) ;
                    fwrite(p + i, 1, k - i, f);
                    if (k < len) fputs("\r\n", f);
                    i = k + 1;
                }
                r = (int64_t)len;
            } else r = (int64_t)fwrite(p, 1, len, f);
            fflush(f);
        } else if (n == 63 && a0 == 0) {
            r = 0;
            while (r < (int64_t)len && cq_h != cq_t) { p[r++] = cq[cq_h]; cq_h = (cq_h + 1) % 512; }
            if (r == 0 && len) r = host_con_read_wait(p, (long)len);   /* a program waits for input */
        } else r = -9;                                     /* EBADF */
    }
    x[10] = (uint64_t)r;
}

/* power off: every hart stops (the first code stays) */
void rv_stop(RV *rv, int code)
{
    Machine *m = rv->m;
    int on = 1;
    if (__atomic_compare_exchange_n(&m->running, &on, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        m->exitcode = code;
    for (int h = 0; h < m->nharts; h++) if (m->hart[h] != rv) rv_hart_wake(m->hart[h]);
}
