/* mtrap.c - x86-64's side of traps, the timer and the system call
 * ABI (riscv64's is arch/riscv64/mtrap.c; docs/PORT-X86-64.md §3).
 * entry.tas saves the registers into struct proc's tf[] (machine.h
 * TF_*) and the vector in x_trap_vec; this file builds the GDT, the
 * IDT and the TSS, remaps the PIC and starts the PIT, maps vectors
 * to the kernel's EXC_* numbers, keeps the timer and the UART behind
 * the polling model (arch_irq_pending/arch_irq_ack: the PIC's EOI is
 * entry.tas's, on entry), parses the Multiboot information into
 * struct bootinfo, and builds the frames of fork, exec, threads and
 * signals.
 *
 * The clock: the PIT runs at 100 Hz from x_trap_init, and
 * arch_clock_ms x_clock_ms below reads its counter, so time
 * advances while the kernel spins. The timer IRQ (from user mode,
 * or waking x_wfi) only takes the kernel to its poll. */
#include "../../kernel.h"
#include <sys/boot.h>

#ifdef __x86_64__

extern long x_tf_ptrs[], x_kstack_tops[], x_trap_rip, x_mbmagic, x_ap_cr3, x_ap_stack, x_ap_online;
extern char x_ap_tramp[], x_ap_tramp_end[];
extern long x_boot_pml4[];
extern long x_stubtab[], x_stub_bad_a, x_stub_spur_a;
extern char kstack_top[];

/* the stub order of entry.tas's x_stubtab */
static int stub_vecs[39] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20,
                             32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 128 };

void x_hang(void);

/* the local APIC's registers, in pmap.c's MMIO window */
static long lapic_r(long off) { return *(volatile unsigned int *)(LAPIC_BASE + off); }
static void lapic_w(long off, long v) { *(volatile unsigned int *)(LAPIC_BASE + off) = (unsigned int)v; }

void x_set_frame(long tf) { x_tf_ptrs[x_hartid()] = tf; }
long x_hartid(void) { return lapic_r(0x20) / 16777216; }   /* the APIC id; CPUs are numbered by it */

long x_sysarg(long *tf, int n)
{
    static int slots[4] = { 7, 6, 2, 10 };     /* rdi, rsi, rdx, r10 */
    return tf[slots[n - 1]];
}

/* ---- descriptors ---- */

static long gdt[5 + 2 * NCPU];                  /* null, kernel and user code and data, then a TSS a CPU */
static struct { long w[13]; } tss[NCPU];        /* rsp0 is the long at byte 4 (see tss_set) */
static long idt[256 * 2];
static char gdt_desc[10], idt_desc[10];         /* a limit and a base, packed base at byte 2 */

static void tss_set(long cpu, long top);

/* a CPU's TSS rsp0: the stack its next trap from user mode lands on -
 * the running thread's own kernel stack (arch_kstack_set, from the
 * scheduler) */
void x_kstack_set(long h, long top) { tss_set(h, top); }

void x_lgdt(char *d);
void x_lidt(char *d);

static void sysdesc(char *d, long base, long limit)
{
    kmemcpy(d, (char *)&limit, 2);
    kmemcpy(d + 2, (char *)&base, 8);
}
void x_ltr(long sel);
void x_reload_segs(void);

static long seg_desc(long access, long flags)
{
    return access * 1099511627776L + flags * 4503599627370496L;   /* access at byte 5, flags at byte 6's high half */
}

static void idt_gate(int v, long addr, long type)
{
    idt[2 * v] = (addr & 0xFFFFL) + 8 * 65536L + type * 1099511627776L + (addr & 0xFFFF0000L) * 4294967296L;
    idt[2 * v + 1] = addr / 4294967296L;
}

static long pic_imr[2] = { 0xEE, 0xFF };   /* the PIC masks: the timer and the UART open */
static long net_line = -1;                  /* the PIC line routed to IRQ_NET, -1 none */
static long last_irq_vec[NCPU];             /* per CPU: the IRQ vector its trap() last took */

#define PIT_HZ 1193182L
#define PIT_DIV 11932L                          /* 100 Hz */

static void pit_start(void)
{
    x_outb(0x43, 0x34);                         /* channel 0, both bytes, rate generator */
    x_outb(0x40, PIT_DIV % 256);
    x_outb(0x40, PIT_DIV / 256);
}

/* the PIT's counts since it started (x_clock_ms in mdev.c turns them
 * into milliseconds): the counter runs down and reloads, so a read
 * above the last means a period went by */
static long pit_periods, pit_last = -1;

static long pit_lock;                           /* the counter's state is one CPU's at a time */

long x_pit_counts(void)
{
    /* the clock is also read without the big lock (an idle CPU
     * timing its sleep), so the latch and the period state take a
     * lock of their own; nothing calls this while holding it */
    while (cas(&pit_lock, 0, 1) != 0) ;
    x_outb(0x43, 0);                            /* latch channel 0 */
    long lo = x_inb(0x40), c = lo + x_inb(0x40) * 256;
    if (pit_last >= 0 && c > pit_last) pit_periods++;
    pit_last = c;
    long r = pit_periods * PIT_DIV + (PIT_DIV - c);
    cas(&pit_lock, 1, 0);
    return r;
}

/* The clock in milliseconds. A PIT read is three port accesses, and
 * under KVM each one leaves the guest (a microsecond or more): with the
 * clock read on every lock and every trap, a system call cost some
 * 10 us. So the PIT only times the TSC once (tsc_calibrate, at
 * arch_timer_start's first call), and from then on the clock is
 * RDTSC, which a VM reads without leaving: the milliseconds the PIT
 * had counted then, plus the TSC's since, at its measured rate. */
static long tsc_per_ms, tsc_base, tsc_ms_base;

static void tsc_calibrate(void)
{
    long p0 = x_pit_counts(), t0 = x_rdtsc(), p1, t1;
    do { p1 = x_pit_counts(); t1 = x_rdtsc(); } while (p1 - p0 < PIT_HZ / 50);   /* 20 ms */
    long us = (p1 - p0) * 1000000 / PIT_HZ;
    long per_ms = us > 0 ? (t1 - t0) * 1000 / us : 0;
    if (per_ms < 1000) return;                  /* below 1 MHz: no TSC worth trusting, the PIT stays */
    tsc_base = t1;
    tsc_ms_base = p1 / (PIT_HZ / 1000);
    tsc_per_ms = per_ms;
}

long x_clock_ms(void)
{
    if (tsc_per_ms) return tsc_ms_base + (x_rdtsc() - tsc_base) / tsc_per_ms;
    return x_pit_counts() / (PIT_HZ / 1000);
}

/* one CPU's TSS stack top (bytes 4..11, across w[0]'s high half) */
static void tss_set(long cpu, long top)
{
    tss[cpu].w[0] = (top & 0xFFFFFFFFL) * 4294967296L;
    tss[cpu].w[1] = top / 4294967296L;
    tss[cpu].w[12] = 104L * 281474976710656L;   /* the I/O bitmap base: none */
}

/* this CPU onto the shared tables: entry.tas, on the boot CPU
 * before kmain and on a started CPU in x_ap64 */
void x_trap_init_cpu(void)
{
    sysdesc(gdt_desc, (long)gdt, sizeof gdt - 1);
    x_lgdt(gdt_desc);
    x_reload_segs();
    sysdesc(idt_desc, (long)idt, sizeof idt - 1);
    x_lidt(idt_desc);
    x_ltr((5 + 2 * x_hartid()) * 8);
    lapic_w(0xF0, 0x1FF);                       /* the local APIC on, spurious at 255 */
    x_ap_online = x_hartid();
}

/* entry.tas, before kmain: descriptors, the PIC, the PIT */
void x_trap_init(void)
{
    gdt[1] = seg_desc(0x9A, 2);                 /* kernel code: L */
    gdt[2] = seg_desc(0x92, 0);                 /* kernel data */
    gdt[3] = seg_desc(0xFA, 2);                 /* user code */
    gdt[4] = seg_desc(0xF2, 0);                 /* user data */
    for (int c = 0; c < NCPU; c++) {
        /* a TSS descriptor (two entries): limit, base, type 9 */
        long tb = (long)&tss[c];                /* a linear address: paging applies */
        gdt[5 + 2 * c] = 103 + (tb & 0xFFFFFFL) * 65536L + 0x89L * 1099511627776L + (tb / 16777216L % 256) * 72057594037927936L;
        gdt[5 + 2 * c + 1] = tb / 4294967296L;
        tss_set(c, (long)kstack_top);           /* rsp0: the boot stack until the scheduler runs */
    }
    for (int v = 0; v < 256; v++) idt_gate(v, x_stub_bad_a, 0x8E);
    for (int i = 0; i < 39; i++) idt_gate(stub_vecs[i], x_stubtab[i], stub_vecs[i] == 128 ? 0xEE : 0x8E);
    idt_gate(255, x_stub_spur_a, 0x8E);
    x_trap_init_cpu();
    /* the PIC: master at vector 32, slave at 40, only the timer
     * (IRQ0) and the UART (IRQ4) unmasked */
    x_outb(0x20, 0x11); x_outb(0xA0, 0x11);
    x_outb(0x21, 32);   x_outb(0xA1, 40);
    x_outb(0x21, 4);    x_outb(0xA1, 2);
    x_outb(0x21, 1);    x_outb(0xA1, 1);
    x_outb(0x21, pic_imr[0]); x_outb(0xA1, pic_imr[1]);
    pit_start();
}

/* start CPU h (smp_start) on the kernel stack at top: the mailbox
 * for the trampoline, an INIT, then the SIPIs; the AP answers in
 * x_ap_online before it wants the kernel lock */
void x_start_ap(long h, long top)
{
    if (h <= 0 || h >= NCPU) return;
    tss_set(h, top);
    x_kstack_tops[h] = top;
    x_ap_cr3 = V2P(x_boot_pml4);   /* identity + kernel map until the high jump (x_vm_ap then loads the kernel table) */
    x_ap_stack = top - RAM_BASE;
    x_ap_online = -1;
    kmemcpy(P2V(0x8000), (char *)x_ap_tramp, (long)(x_ap_tramp_end - x_ap_tramp));
    lapic_w(0x310, h * 16777216);
    lapic_w(0x300, 0x4500);                     /* INIT, assert */
    long t0 = x_pit_counts();
    while (x_pit_counts() - t0 < PIT_HZ / 100) ;
    for (int i = 0; i < 2; i++) {
        lapic_w(0x310, h * 16777216);
        lapic_w(0x300, 0x4608);                 /* SIPI, vector 8: physical 0x8000 */
        t0 = x_pit_counts();
        while (x_pit_counts() - t0 < PIT_HZ / 5000) ;
    }
    t0 = arch_clock_ms();
    while (x_ap_online != h && arch_clock_ms() - t0 < 5000) ;
    if (x_ap_online != h) kprintf("smp: cpu %ld did not start\n", h);
}

/* bring CPU h into the kernel: a fixed IPI at vector 49 */
void x_ipi(long h)
{
    if (h < 0 || h >= NCPU || h == x_hartid()) return;
    long t0 = x_pit_counts();
    while (lapic_r(0x300) & 4096)               /* the last one is still going out */
        if (x_pit_counts() - t0 > PIT_HZ) return;
    lapic_w(0x310, h * 16777216);
    lapic_w(0x300, 49 + 0x4000);                /* fixed, assert */
}

/* ---- the trap itself ---- */

long arch_trap_cause(void)
{
    long h = x_hartid(), v = x_trap_vecs[h];
    if (v >= 32 && v < 50) { last_irq_vec[h] = v; return EXC_IRQ; }
    switch (v) {
    case 128: return EXC_SYSCALL;
    case 14: return x_trap_errs[h] / 2 % 2 ? EXC_PFLT_W : EXC_PFLT_R;
    case 0: return EXC_DIV0;                    /* divide error */
    case 13: return EXC_PRIV;                   /* general protection */
    case 17: return EXC_ALIGN;
    case 16: case 19: return EXC_DIV0;          /* x87 and SIMD floating point: SIGFPE */
    }
    return EXC_ILLEGAL;
}

long arch_trap_value(void)
{
    long h = x_hartid();
    return x_trap_vecs[h] == 14 ? x_get_cr2() : x_trap_errs[h];
}

/* the kernel trapped (entry.tas): nothing to go back to */
void x_kfault(void)
{
    printk_console = 1;
    kprintf("\ntrinix: kernel trap, vector %ld error %ld rip %lx cr2 %lx\n",
            x_trap_vec, x_trap_err, x_trap_rip, x_get_cr2());
    arch_halt(98);
}

/* ---- the timer behind the polling model ---- */
static long tick_ms, next_ms[NCPU];
static long lapic_counts_ms;                    /* the LAPIC timer's counts in 1 ms, calibrated once */

/* a CPU's timer is its LAPIC timer (vector 48, periodic); the PIT
 * runs on as the clock. Calibrated against the PIT on first use. */
void arch_timer_start(long ms)
{
    if (!lapic_counts_ms) {
        lapic_w(0x3E0, 0xB);                    /* divide by 1 */
        lapic_w(0x320, 0x10000);                /* masked, one-shot */
        lapic_w(0x380, 0xFFFFFFFFL);
        long t0 = x_pit_counts(), c0 = lapic_r(0x390);
        while (x_pit_counts() - t0 < PIT_HZ / 100) ;
        lapic_counts_ms = (c0 - lapic_r(0x390)) / 10;
        if (lapic_counts_ms <= 0) lapic_counts_ms = 1000000;
        tsc_calibrate();
        pic_imr[0] |= 1;                        /* the PIT's IRQ is not the timer any more */
        x_outb(0x21, pic_imr[0]);
    }
    tick_ms = ms;
    next_ms[x_hartid()] = arch_clock_ms() + ms;
    lapic_w(0x3E0, 0xB);
    lapic_w(0x320, 48 + 0x20000);               /* vector 48, periodic */
    lapic_w(0x380, lapic_counts_ms * ms);
}

int x_cons_ready(void);

/* a device driver's PIC line becomes IRQ_NET: unmask it (and the
 * cascade for a slave line) */
void x_irq_route(long line)
{
    if (line < 0 || line > 15) return;
    net_line = line;
    if (line < 8) {
        pic_imr[0] &= ~(1 << line);
        x_outb(0x21, pic_imr[0]);
    } else {
        pic_imr[0] &= ~(1 << 2);                /* the slave's cascade */
        x_outb(0x21, pic_imr[0]);
        pic_imr[1] &= ~(1 << (line - 8));
        x_outb(0xA1, pic_imr[1]);
    }
}

static long net_vec(void) { return net_line < 0 ? -1 : net_line < 8 ? 32 + net_line : 40 + net_line - 8; }

/* unmask a PIC line so it wakes a CPU out of x_wfi (the keyboard's
 * IRQ1: arch_irq_pending polls the controller, the IRQ only wakes) */
void x_pic_unmask(long line)
{
    if (line < 0 || line > 15) return;
    if (line < 8) {
        pic_imr[0] &= ~(1 << line);
        x_outb(0x21, pic_imr[0]);
    } else {
        pic_imr[0] &= ~(1 << 2);
        x_outb(0x21, pic_imr[0]);
        pic_imr[1] &= ~(1 << (line - 8));
        x_outb(0xA1, pic_imr[1]);
    }
}

long arch_irq_pending(void)
{
    long h = x_hartid();
    if (last_irq_vec[h] == 48 || x_irq_wakes[h] == 48) return IRQ_TIMER;
    /* a device IRQ that woke this CPU before the tick is also due:
     * say it first, or the timer's ack would clear its only record
     * (the PIC was answered in entry.tas) and it would be lost */
    if (net_line >= 0 && (last_irq_vec[h] == net_vec() || x_irq_wakes[h] == net_vec())) return IRQ_NET;
    if (tick_ms && arch_clock_ms() >= next_ms[h]) return IRQ_TIMER;
    if (last_irq_vec[h] == 49 || x_irq_wakes[h] == 49) return IRQ_IPI;
    /* the PS/2 keyboard typed: its bytes went to the screen's
     * terminal in the poll; IRQ_CON also lets handle_irqs pick
     * up anything the serial port has */
    if (x_ps2_poll()) return IRQ_CON;
    if (x_cons_ready()) return IRQ_CON;
    return 0;
}

void arch_irq_ack(long n)
{
    long h = x_hartid();
    if (n == IRQ_NET) {
        if (last_irq_vec[h] == net_vec()) last_irq_vec[h] = 0;
        if (x_irq_wakes[h] == net_vec()) x_irq_wakes[h] = 0;
        return;
    }
    if (n == IRQ_IPI) {
        if (last_irq_vec[h] == 49) last_irq_vec[h] = 0;
        if (x_irq_wakes[h] == 49) x_irq_wakes[h] = 0;
        return;
    }
    if (n != IRQ_TIMER) return;
    if (last_irq_vec[h] == 48) last_irq_vec[h] = 0;
    if (x_irq_wakes[h] == 48) x_irq_wakes[h] = 0;
    long now = arch_clock_ms();
    next_ms[h] += tick_ms;
    if (next_ms[h] <= now) next_ms[h] = now + tick_ms;   /* ticks missed: no burst */
}

/* an IRQ trap (entry.tas's user path) always came from user mode */
int arch_irq_from_user(void) { return 1; }

/* ---- frames ---- */

void arch_fork_frame(struct proc *child, struct proc *parent)
{
    kmemcpy((char *)child->tf, (char *)parent->tf, sizeof(parent->tf));
    child->tf[TF_RAX] = 0;
}

void arch_exec_frame(struct proc *p, long pc, long sp)
{
    kmemset((char *)p->tf, 0, sizeof(p->tf));
    p->tf[TF_RSP] = sp;
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = USER_RFLAGS;
    /* a program starts as on any x86-64 system: SIMD exceptions
     * masked, so 1.0/0 is inf. With 0 every one was unmasked and a
     * division by zero trapped (#XM) on a real CPU; QEMU's TCG never
     * raises #XM, so only KVM showed it (top on Proxmox). */
    p->tf[TF_MXCSR] = MXCSR_INIT;
}

void arch_thread_frame(struct proc *p, long pc, long sp)
{
    p->tf[TF_RAX] = 0;
    p->tf[TF_RSP] = sp;
    p->tf[5] = 0;                     /* rbp */
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = USER_RFLAGS;
}

/* enter handler h for sig: the whole frame at sp + 8, above it the
 * mask, the restart word and the siginfo; the word at sp is the
 * return address (the trampoline), since a handler returns with RET.
 * Arguments in rdi, rsi, rdx. -1: the stack cannot take it. */
#define SIW ((long)((sizeof(struct ksiginfo) + WORD - 1) / WORD))
int arch_sig_push(struct proc *p, int sig, long h, long mask, long rs, struct ksiginfo *si)
{
    long total = (TF_WORDS + 2 + SIW) * WORD + 8;
    long sp = (p->tf[TF_RSP] - total) / 16 * 16;
    if (sp % 16 == 0) sp += 8;                  /* sp + 8 holds the frame; the handler enters as called */
    long frame = sp + 8, sv = frame + (TF_WORDS + 2) * WORD, extra[2] = { mask, rs };
    if (copyout(p, sp, (char *)&p->tg->sigtramp, 8) < 0 ||
        copyout(p, frame, (char *)p->tf, TF_WORDS * WORD) < 0 ||
        copyout(p, frame + TF_WORDS * WORD, (char *)extra, sizeof extra) < 0 ||
        copyout(p, sv, (char *)si, sizeof *si) < 0) return -1;
    p->tf[TF_RSP] = sp;
    p->tf[7] = sig;                             /* rdi */
    p->tf[6] = sv;                              /* rsi */
    p->tf[2] = 0;                               /* rdx: the context */
    p->tf[TF_PC] = h;
    p->tf[TF_ST] = USER_RFLAGS;
    for (int i = TF_MXCSR; i < TF_WORDS; i++) p->tf[i] = 0;
    p->tf[TF_MXCSR] = MXCSR_INIT;               /* a handler starts with the defaults */
    return 0;
}

/* sigreturn: the frame is at sp (the handler's RET consumed the
 * trampoline word), the mask and rs above it. rflags never comes
 * from user memory beyond the arithmetic bits the handler could
 * set anyway; take ours. */
int arch_sig_pop(struct proc *p, long *mask, long *rs)
{
    long saved[TF_WORDS + 2];
    if (copyin(p, (char *)saved, p->tf[TF_RSP], (TF_WORDS + 2) * WORD) < 0) return -1;
    *mask = saved[TF_WORDS];
    *rs = saved[TF_WORDS + 1];
    for (int i = 0; i <= TF_PC; i++) p->tf[i] = saved[i];
    for (int i = TF_MXCSR; i < TF_WORDS; i++) p->tf[i] = saved[i];
    p->tf[TF_MXCSR] &= MXCSR_BITS;              /* reserved bits would fault in the kernel's LDMXCSR */
    p->tf[TF_ST] = USER_RFLAGS;
    return 0;
}

/* a core dump's registers: pc, status, and rax..r15 (CORE_NREGS) */
void arch_core_regs(struct proc *p, long *pc, long *st, long *regs)
{
    *pc = p->tf[TF_PC];
    *st = p->tf[TF_ST];
    for (int i = 0; i < TF_NREGS; i++) regs[i] = p->tf[i];
}

/* ---- Multiboot information into struct bootinfo ---- */

static struct bootinfo x_bi;
static int x_bi_done;
static long x_memsz_cached;
static int x_argi;

static long u32at(char *p) { long v; kmemcpy((char *)&v, p, 4); return v & 0xFFFFFFFFL; }

static int sig_eq(unsigned char *p, char *sig, int n)
{
    for (int i = 0; i < n; i++) if (p[i] != (unsigned char)sig[i]) return 0;
    return 1;
}

/* the CPUs the ACPI MADT lists as enabled, by APIC id: the count
 * when the ids are exactly 0..n-1 (CPUs are numbered by APIC id),
 * else 1 */
static long x_acpi_cpus(void)
{
    unsigned char *rsdp = 0;
    for (int area = 0; area < 2 && !rsdp; area++) {
        long base, len;
        if (area == 0) {
            unsigned short seg;
            kmemcpy((char *)&seg, P2V(0x40E), 2);
            base = seg * 16;
            len = 1024;
            if (!base) continue;
        } else { base = 0xE0000; len = 0x20000; }
        for (long at = base; at + 20 <= base + len; at += 16) {
            unsigned char *q = (unsigned char *)P2V(at);
            if (!sig_eq(q, "RSD PTR ", 8)) continue;
            long sum = 0;
            for (int i = 0; i < 20; i++) sum += q[i];
            if (sum % 256 == 0) { rsdp = q; break; }
        }
    }
    if (!rsdp) return 1;
    int rev = rsdp[15];
    long sdt;
    if (rev >= 2) kmemcpy((char *)&sdt, (char *)rsdp + 24, 8);
    else { unsigned int a; kmemcpy((char *)&a, (char *)rsdp + 16, 4); sdt = a; }
    unsigned char *t = (unsigned char *)P2V(sdt);
    long tlen;
    { unsigned int a; kmemcpy((char *)&a, (char *)t + 4, 4); tlen = a; }
    long esz = rev >= 2 ? 8 : 4, seen = 0, n = 0;
    for (long e = 36; e + esz <= tlen; e += esz) {
        long addr;
        if (esz == 8) kmemcpy((char *)&addr, (char *)t + e, 8);
        else { unsigned int a; kmemcpy((char *)&a, (char *)t + e, 4); addr = a; }
        unsigned char *m = (unsigned char *)P2V(addr);
        if (!sig_eq(m, "APIC", 4)) continue;
        long mlen;
        { unsigned int a; kmemcpy((char *)&a, (char *)m + 4, 4); mlen = a; }
        /* the LAPIC address (m + 36) must be the one the MMIO window maps */
        { unsigned int a; kmemcpy((char *)&a, (char *)m + 36, 4); if (a != 0xFEE00000) return 1; }
        for (long o = 44; o + 2 <= mlen;) {
            int type = m[o], elen = m[o + 1];
            if (elen < 2) break;
            if (type == 0 && elen >= 8) {
                unsigned int flags;
                kmemcpy((char *)&flags, (char *)m + o + 4, 4);
                long id = m[o + 3];
                if ((flags & 1) && id < NCPU && !(seen & (1 << id))) { seen |= 1 << id; n++; }
                else if (flags & 1) return 1;
            }
            o += elen;
        }
        break;
    }
    return n > 1 && seen == (1 << n) - 1 ? n : 1;
}

static void x_bi_fill(void)
{
    if (x_bi_done) return;
    x_bi_done = 1;
    x_memsz_cached = 256L * 1024 * 1024;        /* without the information: 256 MiB */
    x_bi.slot = -1;
    if (x_mbmagic != 0x2BADB002L || !x_mbinfo) return;
    char *bi = P2V(x_mbinfo);
    long flags = u32at(bi), memtop = 0;
    if (flags & 4) {                            /* the command line's physical address */
        char *cl = P2V(u32at(bi + 16));
        long n = 0;
        while (n < 127 && cl[n]) { x_bi.args[n] = cl[n]; n++; }
        x_bi.args[n] = 0;
    }
    if (flags & 64) {                           /* the memory map */
        long mlen = u32at(bi + 44);
        char *m = P2V(u32at(bi + 48)), *mend = m + mlen;
        while (m + 24 <= mend) {
            long base, len, esz = u32at(m);
            kmemcpy((char *)&base, m + 4, 8);
            kmemcpy((char *)&len, m + 12, 8);
            if (esz < 20) break;
            if (u32at(m + 20) == 1 && base <= 1048576 && base + len > memtop)
                memtop = base + len;            /* usable RAM reaching the kernel */
            m += esz + 4;
        }
    }
    if (!memtop && flags & 1) memtop = 1048576 + u32at(bi + 8) * 1024;   /* mem_upper, KiB */
    if (memtop > 16L * 1024 * 1024) x_memsz_cached = memtop < RAM_BASE ? memtop : RAM_BASE;
    x_bi.magic = BI_MAGIC;
    x_bi.version = BI_VERSION;
    x_bi.size = sizeof(struct bootinfo);
    x_bi.firmware = 100;
    x_bi.memsz = x_memsz_cached;
    x_bi.nharts = x_acpi_cpus();
    x_bi.con_tty = 1;
    x_bi.timer = 1;
    x_bi.entropy = 1;
    x_bi.rtc = arch_epoch();
    x_bi.slot = -1;
    /* booted from the disk by our loader (os/boot/x86_64): it left
     * the slot it booted, and why, in a struct bootinfo at the
     * mailbox's 0x7300 (mbr.tas) - kinstall and the good-start
     * confirmation work from those fields, as on the other
     * machines. Under QEMU -kernel there is none (slot -1). */
    struct bootinfo *lb = (struct bootinfo *)P2V(0x7300);
    if (lb->magic == BI_MAGIC && lb->slot >= 0) {
        x_bi.bootfmt = lb->bootfmt;
        x_bi.slot = lb->slot;
        x_bi.active = lb->active;
        x_bi.fallback = lb->fallback;
        x_bi.failed = lb->failed;
        x_bi.tries = lb->tries;
        x_bi.maxtries = lb->maxtries;
        x_bi.gen = lb->gen;
        x_bi.kwords = lb->kwords;
        x_bi.ksum = lb->ksum;
        x_bi.disk_blocks = lb->disk_blocks;
        for (int i = 0; i < 17 && lb->build[i]; i++) x_bi.build[i] = lb->build[i];
    }
}

struct bootinfo *x_bootinfo(void) { x_bi_fill(); return &x_bi; }
long x_memsize(void) { x_bi_fill(); return x_memsz_cached; }
void x_bootargs_rewind(void) { x_bi_fill(); x_argi = 0; }
long x_bootargs_getc(void) { return x_bi.args[x_argi] ? (unsigned char)x_bi.args[x_argi++] : 0; }

/* stop the machine: QEMU's debug exit (its status is (code << 1) |
 * 1) and the Bochs power port, then halt */
void x_halt(long code)
{
    x_outb(0x501, code % 128);                  /* the suites' QEMU leaves here with the code */
    if (code == 254) {                          /* a reboot: reset the machine */
        x_outb(0xCF9, 2);                       /* the chipset's reset control (i440fx, q35, */
        x_outb(0xCF9, 6);                       /* real PCs): a hard reset */
        for (int i = 0; i < 100000 && x_inb(0x64) & 2; i++) ;
        x_outb(0x64, 0xFE);                     /* else the keyboard controller's reset line */
        x_triple_fault();                       /* else an empty IDT and a fault: the CPU resets */
    }
    x_outw(0x604, 0x2000);                      /* QEMU SeaBIOS PM1 control: S5, SLP_EN */
    x_outb(0xB004, 0);
    x_hang();
}

/* trc's runtime helper on trivm (C's &); sysfile.c calls it by name */
long __and(long a, long b) { return a & b; }

#endif
