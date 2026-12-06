/* dev.c - console, disk, timer, IRQ and control registers (ISA v2).
 * Register map: docs/ISA.md "Device and control registers". */
#include "vm.h"
#include "../disk.h"
#include <stdlib.h>
#include <string.h>

/* ENTROPY: 32 bits from the host's random source (its kernel's CSPRNG,
 * host_entropy), taken 256 bytes at a time */
uint32_t entropy32(void)
{
    static unsigned char buf[256];
    static int pos = sizeof buf;
    if (pos + 4 > (int)sizeof buf) {
        if (!host_entropy(buf, sizeof buf)) {
            fprintf(stderr, "trivm: no random bytes from the host\n");
            exit(70);
        }
        pos = 0;
    }
    uint32_t v = (uint32_t)buf[pos] | (uint32_t)buf[pos + 1] << 8 |
                 (uint32_t)buf[pos + 2] << 16 | (uint32_t)buf[pos + 3] << 24;
    memset(buf + pos, 0, 4);
    pos += 4;
    return v;
}

static int host_idx, boot_idx;
const char *boot_args = "";        /* -B: kernel.bootargs */

/* ---------- clock ---------- */

static double t0_ms = -1, boot_ms;

double clock_ms(void)
{
    double now = host_now_ms();
    if (t0_ms < 0) t0_ms = now;
    return now - t0_ms;
}

/* the guest's clock (R_CLOCK) starts again at each boot, a reboot
 * included: the kernel's uptime is its own, not the emulator's */
void clock_boot(void) { boot_ms = clock_ms(); }

/* ---------- console ---------- */

static int con_eof;
/* the console's IRQ and a guest that looks before it acknowledges, as on
 * RV64 (emulator/src/rv64/dev.c, con_seq): an IACK after the guest read
 * CON_STAT or CON_IN keeps the IRQ when stdin brought something after
 * that read; an IACK without such a read clears it */
static unsigned con_seq, con_seen;
static int con_looked;
static int cpq[512], cpq_h, cpq_t;          /* decoded codepoint queue */
static int u8_need, u8_acc;

void con_init(void) { host_con_init(); }

/* a newline goes out as CR LF to a terminal (the host's own LF -> CR LF
 * is off, host.h), unless the guest set CON_MODE to 0: its console's
 * ONLCR is off, and a LF only moves down (screen moves the cursor so) */
static void con_out(Mach *m, int64_t v)
{
    mon_lock();                              /* the status line is drawn by another hart */
    mon_guest_char(v);
    char b[4];
    int n = 0;
    if (v == 10) {
        if (!m->con_lf && host_out_cr()) b[n++] = '\r';
        b[n++] = '\n';
    }
    else if (v == 13 || v == 8 || v == 9 || v == 7 || v == 27 || (v >= 32 && v < 127)) b[n++] = (char)v;
    else if (v >= 128 && v < 0x800) {
        b[n++] = (char)(0xC0 | (v >> 6));
        b[n++] = (char)(0x80 | (v & 0x3F));
    } else if (v >= 0x800 && v < 0x10000) {
        b[n++] = (char)(0xE0 | (v >> 12));
        b[n++] = (char)(0x80 | ((v >> 6) & 0x3F));
        b[n++] = (char)(0x80 | (v & 0x3F));
    }
    if (n) { fwrite(b, 1, (size_t)n, stdout); fflush(stdout); }
    mon_after_output();
    mon_unlock();
}

static void cpq_push(int cp)
{
    if ((cpq_t + 1) % 512 != cpq_h) { cpq[cpq_t] = cp; cpq_t = (cpq_t + 1) % 512; }
}

/* pull available host bytes into the codepoint queue; returns how many
 * bytes arrived (the console IRQ is raised on new input, edge style) */
static int con_fill(void)
{
    unsigned char buf[64];
    int got = 0;
    if (con_eof) return 0;
    for (;;) {
        int used = (cpq_t - cpq_h + 512) % 512;
        if (511 - used < (int)sizeof buf) return got;   /* no room: leave it in the host */
        long n = host_con_read(buf, sizeof buf);
        if (n == 0) { con_eof = 1; got++; con_seq++; return got; }
        if (n < 0) return got;
        got += (int)n;
        con_seq++;
        for (long i = 0; i < n; i++) {
            int b = buf[i];
            if (b == 0x1d && host_in_tty()) {          /* Ctrl-]: power off */
                fprintf(stderr, "\r\n[trivm: quit]\r\n");
                exit(0);
            }
            if (u8_need) {
                if ((b & 0xC0) == 0x80) {
                    u8_acc = (u8_acc << 6) | (b & 0x3F);
                    if (--u8_need == 0) cpq_push(u8_acc);
                    continue;
                }
                u8_need = 0;
            }
            if (b < 0x80) cpq_push(b);
            else if ((b & 0xE0) == 0xC0) { u8_need = 1; u8_acc = b & 0x1F; }
            else if ((b & 0xF0) == 0xE0) { u8_need = 2; u8_acc = b & 0x0F; }
        }
        if (n < (long)sizeof buf) return got;
    }
}

static int con_ready(void) { return cpq_h != cpq_t; }

static int64_t con_in(void)
{
    con_fill();
    con_seen = con_seq;
    con_looked = 1;
    if (cpq_h != cpq_t) { int c = cpq[cpq_h]; cpq_h = (cpq_h + 1) % 512; return c; }
    return con_eof ? -1 : 0;
}

/* ---------- disk ---------- */

int blk_attach(Mach *m, const char *path)
{
    m->blk = disk_open(path);
    if (!m->blk) return 0;
    fseeko(m->blk, 0, SEEK_END);
    m->blk_size = (int64_t)ftello(m->blk) / (SECT_WORDS * 8);
    return 1;
}

static void blk_cmd(VM *vm, int64_t cmd)
{
    Mach *m = vm->m;
    uint64_t buf[SECT_WORDS];
    int64_t s = m->blk_sect, a = m->blk_buf;
    m->blk_stat = -1;
    if (cmd == 0) {                          /* flush: the image onto the host's disk (../disk.c) */
        m->blk_stat = disk_flush(m->blk, "guest");
        return;
    }
    if (!m->blk || s < 0 || s >= m->blk_size) return;
    if (a < 0 || a % 3 || a + SECT_WORDS * 3 > vm->memsz) return;
    if (fseeko(m->blk, (off_t)(s * SECT_WORDS * 8), SEEK_SET)) return;
    if (cmd > 0) {
        if (fread(buf, 8, SECT_WORDS, m->blk) != SECT_WORDS) return;
        for (int i = 0; i < SECT_WORDS; i++) mem_ww(vm, a + i * 3, bct_to_val(buf[i]));
        m->disk_rd++;
    } else {
        m->disk_wr++;
        for (int i = 0; i < SECT_WORDS; i++) buf[i] = val_to_bct(mem_rw(vm, a + i * 3));
        disk_written();                      /* even a short write may have changed the file */
        if (fwrite(buf, 8, SECT_WORDS, m->blk) != SECT_WORDS) return;
        fflush(m->blk);
    }
    m->blk_stat = 0;
}

/* ---------- irq ---------- */

static void set_pend(VM *vm, int n, int on)
{
    vm->pend[n] = on;
    vm->anypend = 0;
    for (int i = 1; i < IRQ_N; i++) vm->anypend |= vm->pend[i];
}

/* each hart: its timer and IPIs; hart 0 also the console */
void dev_poll(VM *vm)
{
    if (vm->hartid == 0) mon_tick(vm, 0);
    if (vm->tmr_ms > 0) {
        double now = clock_ms();
        if (now >= vm->next_tick) {
            set_pend(vm, IRQ_TIMER, 1);
            vm->next_tick += vm->tmr_ms;
            if (vm->next_tick < now) vm->next_tick = now + vm->tmr_ms;
        }
    }
    if (__atomic_exchange_n(&vm->ipi, 0, __ATOMIC_SEQ_CST)) set_pend(vm, IRQ_IPI, 1);
    if (vm->hartid == 0) {
        pthread_mutex_lock(&vm->m->dev);
        int got = con_fill();
        pthread_mutex_unlock(&vm->m->dev);
        if (got > 0) set_pend(vm, IRQ_CON, 1);
        if (vm->m->net && net_poll(vm)) set_pend(vm, IRQ_NET, 1);
        if (host_take_power()) set_pend(vm, IRQ_POWER, 1);
    }
}

/* WFI: sleep until an IRQ: the timer, an IPI (the wake pair) or, on
 * hart 0, console input or a frame (the NIC also uses the wake pair).
 * An IPI that arrived before is latched. */
void dev_wait(VM *vm)
{
    for (;;) {
        dev_poll(vm);
        if (vm->anypend || !__atomic_load_n(&vm->running, __ATOMIC_RELAXED)) return;
        double wait = 1000;
        int con = vm->hartid == 0 && !con_eof;
        if (vm->tmr_ms > 0) {
            wait = vm->next_tick - clock_ms();
            if (wait < 0) wait = 0;
        } else if (!con && vm->hartid == 0 && !vm->m->net) {
            fprintf(stderr, "\n[wfi: nothing can wake the machine]\n");
            vm->exitcode = 71;
            mach_stop(vm->m, 71);
            return;
        }
        struct pollfd p[2] = { { con ? host_con_fd() : -1, POLLIN, 0 }, { vm->wake[0], POLLIN, 0 } };
        if (wait > 250) wait = 250;
        double t0 = clock_ms();
        host_poll(p, 2, (int)(wait + 0.999));   /* not before the tick */
        if (p[1].revents) host_drain(vm->wake[0]);
        vm->wait_ms += clock_ms() - t0;
    }
}

/* ---------- register file ---------- */

/* per-hart registers need no lock; the shared devices take m->dev */
int64_t dev_read(VM *vm, int64_t a)
{
    Mach *m = vm->m;
    int64_t v = 0;
    switch (a) {
    case R_IE:       return vm->ie;
    case R_IPEND: {
        for (int i = 1; i < IRQ_N; i++) if (vm->pend[i]) return i;
        return 0;
    }
    case R_MEMSZ:    return vm->memsz;
    case R_TVEC:     return vm->tvec;
    case R_EPC:      return vm->epc;
    case R_ECAUSE:   return vm->ecause;
    case R_EVAL:     return vm->eval;
    case R_ESTAT:    return vm->estat;
    case R_SCRATCH0: return vm->scratch0;
    case R_SCRATCH1: return vm->scratch1;
    case R_PTBR:     return vm->ptbr;
    case R_PTLEN:    return vm->ptlen;
    case R_HARTID:   return vm->hartid;
    case R_NHARTS:   return m->nharts;
    case R_HART_PC:  return m->start_pc;
    case R_TMR:      return vm->tmr_ms;
    case R_CLOCK:    return (int64_t)(clock_ms() - boot_ms);
    case R_RTC:      return (int64_t)time(NULL);
    case R_INSTRET:  return (int64_t)(vm->steps / 1000);
    case R_UINSTRET: return (int64_t)(vm->usteps / 1000);
    case R_IDLEMS:   return (int64_t)vm->wait_ms;
    case R_NET_MACLO: case R_NET_MACHI: case R_NET_TXADDR: case R_NET_RXADDR:
    case R_NET_RXLEN: case R_NET_STAT:
        return net_read(vm, a);
    }
    pthread_mutex_lock(&m->dev);
    switch (a) {
    case R_CON_STAT: con_fill(); v = con_ready() ? 1 : con_eof ? -1 : 0; con_seen = con_seq; con_looked = 1; break;
    case R_CON_IN:   v = con_in(); break;
    case R_BLK_SECT: v = m->blk_sect; break;
    case R_BLK_BUF:  v = m->blk_buf; break;
    case R_BLK_STAT: v = m->blk_stat; break;
    case R_BLK_SIZE: v = m->blk ? m->blk_size : 0; break;
    case R_CON_ROWS: v = mon_rows(); break;
    case R_CON_COLS: v = mon_cols(); break;
    case R_CON_TTY:  v = host_in_tty() ? 1 : 0; break;
    case R_MON_FREE: v = m->hint_free; break;
    case R_MON_NPROC: v = m->hint_nproc; break;
    case R_BOOTARGS:
        v = boot_idx < (int)strlen(boot_args) ? (unsigned char)boot_args[boot_idx++] : 0;
        break;
    case R_ENTROPY: v = (int64_t)entropy32(); break;
    case R_HOSTINFO: {
        const char *d = host_desc();
        v = host_idx < (int)strlen(d) ? (unsigned char)d[host_idx++] : 0;
        break;
    }
    }
    pthread_mutex_unlock(&m->dev);
    return v;
}

void dev_write(VM *vm, int64_t a, int64_t v)
{
    Mach *m = vm->m;
    switch (a) {
    case R_IE:       vm->ie = v > 0; return;
    case R_IACK:     /* the console's: see con_seq above */
        if (v == IRQ_CON) {
            set_pend(vm, IRQ_CON, con_looked && con_seq != con_seen);
            con_looked = 0;
        } else if (v > 0 && v < IRQ_N) set_pend(vm, (int)v, 0);
        return;
    case R_TVEC:     vm->tvec = v; return;
    case R_EPC:      vm->epc = v; return;
    case R_ESTAT:    vm->estat = v; return;
    case R_SCRATCH0: vm->scratch0 = v; return;
    case R_SCRATCH1: vm->scratch1 = v; return;
    case R_PTBR:     vm->ptbr = v; tlb_flush(vm); return;
    case R_PTLEN:    vm->ptlen = v; tlb_flush(vm); return;
    case R_TMR:
        vm->tmr_ms = v > 0 ? v : 0;
        vm->next_tick = clock_ms() + vm->tmr_ms;
        return;
    case R_IPI:                         /* wake hart v with IRQ_IPI */
        if (v >= 0 && v < m->nharts) {
            __atomic_store_n(&m->hart[v]->ipi, 1, __ATOMIC_SEQ_CST);
            hart_wake(m->hart[v]);
        }
        return;
    case R_HART_START: hart_start(m, (int)v, m->start_pc); return;
    case R_NET_TXADDR: case R_NET_TXLEN: case R_NET_RXADDR: case R_NET_RXCTL:
        net_write(vm, a, v); return;
    }
    pthread_mutex_lock(&m->dev);
    switch (a) {
    case R_CON_OUT:  con_out(m, v); break;
    case R_CON_MODE: m->con_lf = v == 0; break;
    case R_BLK_CMD:  blk_cmd(vm, v); break;
    case R_BLK_SECT: m->blk_sect = v; break;
    case R_BLK_BUF:  m->blk_buf = v; break;
    case R_MON_FREE: m->hint_free = v; break;
    case R_HOSTINFO: host_idx = (int)v; break;
    case R_BOOTARGS: boot_idx = (int)v; break;
    case R_MON_NPROC: m->hint_nproc = v; break;
    case R_HART_PC:  m->start_pc = v; break;
    }
    pthread_mutex_unlock(&m->dev);
}
