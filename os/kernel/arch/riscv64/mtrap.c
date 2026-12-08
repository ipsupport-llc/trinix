/* mtrap.c - riscv64's side of traps, the timer and the system call ABI
 * (trivm's is arch/trivm/mtrap.c; docs/ARCH-PORT.md). entry.tas saves
 * x0..x31, sepc and sstatus into struct proc's tf[] (machine.h TF_*);
 * this file maps scause to the kernel's EXC_* numbers, keeps the timer
 * (Sstc's stimecmp) and the device IRQ behind trivm's polling model
 * (arch_irq_pending/arch_irq_ack), and builds the frames of fork, exec,
 * threads and signals.
 *
 * Floating point: the frame also holds fcsr and f0..f31 (entry.tas saves
 * them when the process dirtied them). Fork and a new thread get a copy,
 * exec starts with zeros, a signal handler starts with zeros and
 * sigreturn brings back the interrupted values. Whenever this file
 * rewrites a frame it forgets that any hart holds that frame's f
 * registers (rv_fp_owner), so the exit loads them again.
 *
 * Harts (docs/ARCH-PORT.md "SBI"): under the SBI firmware the kernel
 * starts the other harts with HSM hart_start and wakes them with IPI
 * send_ipi; an IPI arrives as the supervisor software interrupt (sip
 * SSIP). Each hart has its own timer (its stimecmp) and its struct in
 * rv_harts[] (entry.tas), whose address the hart's trap frame carries
 * in its x0 slot. */
#include "../../kernel.h"

#ifdef __riscv
#include "board.h"

/* entry.tas: per hart, the frame whose f registers it holds; the harts'
 * structs; whether the SBI firmware started the kernel */
extern long rv_fp_owner[NCPU], rv_harts[2 * NCPU];
void rv_clear_ssip(void);
void ap_entry(void);

static void fp_forget(struct proc *p)
{
    for (int h = 0; h < NCPU; h++) if (rv_fp_owner[h] == (long)p->tf) rv_fp_owner[h] = 0;
}

/* ---- harts, through SBI ---- */
#define SBI_EXT_HSM 0x48534DL
#define SBI_EXT_IPI 0x735049L
#define SBI_EXT_RFENCE 0x52464e43L
#define SBI_EXT_TIME 0x54494d45L

/* leaving for user mode with frame tf: trap_entry finds this hart's
 * struct in its x0 slot, and the frame in sscratch */
void rv_set_frame(long tf)
{
    ((long *)tf)[0] = (long)&rv_harts[2 * arch_hartid()];
    rv_set_sscratch(tf);
}

/* bring hart h into the kernel: an IPI, a supervisor software interrupt there */
void rv_ipi(long h)
{
    if (!rv_sbi_present || h < 0 || h >= NCPU) return;
    if (rv_board) rv_sbi(SBI_EXT_IPI, 0, 1, rv_hw.hart[h], 0, 0);
    else rv_sbi(SBI_EXT_IPI, 0, 1L << h, 0, 0, 0);
}

/* start hart h at ap_entry with its kernel stack top (smp_start) */
void rv_start_hart(long h, long top)
{
    if (!rv_sbi_present || h <= 0 || h >= NCPU) return;
    rv_harts[2 * h] = top;
    rv_harts[2 * h + 1] = h;
    long id = rv_board ? rv_hw.hart[h] : h;
    long err = rv_sbi(SBI_EXT_HSM, 0, id, (long)ap_entry, (long)&rv_harts[2 * h], 0);
    if (err) kprintf("smp: hart %ld did not start (SBI error %ld)\n", h, err);
}

/* RFENCE completes before the caller can reuse the unmapped frames. */
int rv_tlb_remote(long mask)
{
    if (!rv_board) return 0;
    if (!mask) return 1;
    rv_io_fence();                     /* publish the PTE writes before the remote fence */
    for (int h = 0; h < rv_hw.nharts; h++)
        if ((mask & (1L << h)) && rv_sbi(SBI_EXT_RFENCE, 1, 1, rv_hw.hart[h], 0, -1))
            panic("SBI remote SFENCE.VMA failed");
    return 1;
}

/* the frame's floating point as after a reset: zeros, FS Initial */
static void fp_fresh(struct proc *p)
{
    for (int i = TF_FCSR; i < TF_WORDS; i++) p->tf[i] = 0;
    fp_forget(p);
}

/* scause: the interrupt bit makes it negative */
long arch_trap_cause(void)
{
    long c = rv_scause();
    if (c < 0) return EXC_IRQ;
    switch (c) {
    case 8: return EXC_SYSCALL;                 /* ECALL from U mode */
    case 1: case 5: case 12: case 13: return EXC_PFLT_R;   /* access and page faults: fetch, load */
    case 7: case 15: return EXC_PFLT_W;         /* store/AMO */
    case 4: case 6: return EXC_ALIGN;
    }
    return EXC_ILLEGAL;                         /* 2 illegal instruction, 3 breakpoint */
}

long arch_trap_value(void) { return rv_stval(); }

/* the kernel trapped (entry.tas): nothing to go back to */
/* instruction caches: each hart fences once it may see code written
 * since its last fence (the generation is read under the big lock) */
static long icgen, icseen[NCPU];
void rv_sync_icache(void) { icgen++; icseen[arch_hartid()] = icgen; rv_fence_i(); }
void rv_icache_check(long h)
{
    if (icseen[h] != icgen) { icseen[h] = icgen; rv_fence_i(); }
}

void rv_kfault(void)
{
    printk_console = 1;
    kprintf("\ntrinix: kernel trap, scause %ld sepc %lx stval %lx\n", rv_scause(), rv_sepc(), rv_stval());
    panic_halt(98);                     /* a board reboots after kernel.panic seconds, as for a panic */
}

/* ---- the timer: mtime counts at 10 MHz on trivm's RV64 core ---- */
#define MTIME_PER_MS 10000
static long tick_mt, next_mt[NCPU];                  /* each hart's next tick */
static long sd_mt[NCPU];                            /* optional DAT0 recheck */

static void set_timer(long h)
{
    long next = next_mt[h];
    if (sd_mt[h] && sd_mt[h] < next) next = sd_mt[h];
    if (!rv_board || rv_hw.sstc[h]) rv_set_stimecmp(next);
    else if (rv_sbi(SBI_EXT_TIME, 0, next, 0, 0, 0)) panic("SBI set_timer failed");
}

void rv_sd_timer(int on)
{
    long h = arch_hartid();
    if (!on && !sd_mt[h]) return;
    sd_mt[h] = on ? rv_time() + rv_hw.timebase / 1000 : 0;
    set_timer(h);
}

void arch_timer_start(long ms)
{
    long h = arch_hartid();
    tick_mt = rv_board ? ms * rv_hw.timebase / 1000 : ms * MTIME_PER_MS;
    next_mt[h] = rv_time() + tick_mt;
    set_timer(h);
}

/* the timer when it is due, then an IPI, then a device: on a board each
 * hart claims from its own PLIC context (the devices kernel.irq.* sent
 * it); under QEMU's own interrupt port (IPEND) hart 0 takes them all; 0
 * none */
long arch_irq_pending(void)
{
    long h = arch_hartid();
    long now = rv_time();
    if (sd_mt[h] && now >= sd_mt[h]) {
        sd_mt[h] = 0;
        set_timer(h);
    }
    if (tick_mt && next_mt[h] && now >= next_mt[h]) return IRQ_TIMER;
    if (rv_sip() & 2) return IRQ_IPI;
    if (rv_board) return rv_board_irq_pending();   /* each hart its own PLIC context */
    return h != 0 ? 0 : MMIO(R_IPEND);
}

void arch_irq_ack(long n)
{
    if (n == IRQ_IPI) { rv_clear_ssip(); return; }
    if (n != IRQ_TIMER) { if (!rv_board) MMIO(R_IACK) = n; return; }
    long h = arch_hartid(), now = rv_time();
    next_mt[h] += tick_mt;
    if (next_mt[h] <= now) next_mt[h] = now + tick_mt;   /* ticks missed: no burst */
    set_timer(h);
}

/* did the interrupt come from user mode? sstatus.SPP in the frame */
int arch_irq_from_user(void) { return (unsigned long)((long *)curtf)[TF_ST] / 256 % 2 == 0; }

/* fork: the child has the parent's registers and sees 0 */
void arch_fork_frame(struct proc *child, struct proc *parent)
{
    kmemcpy((char *)child->tf, (char *)parent->tf, sizeof(parent->tf));
    child->tf[TF_A0] = 0;
    fp_forget(child);
}

/* exec: a fresh frame, entering the program at pc with stack sp */
void arch_exec_frame(struct proc *p, long pc, long sp)
{
    kmemset((char *)p->tf, 0, sizeof(p->tf));
    p->tf[TF_SP] = sp;
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = SSTATUS_SPIE + SSTATUS_FS_INITIAL;
    fp_forget(p);
}

/* a new thread (a copy of its creator): starts at pc with stack sp */
void arch_thread_frame(struct proc *p, long pc, long sp)
{
    p->tf[TF_A0] = 0;
    p->tf[TF_SP] = sp;
    p->tf[8] = 0;                     /* s0 */
    p->tf[TF_RA] = 0;                 /* the entry must not return */
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = SSTATUS_SPIE + SSTATUS_FS_CLEAN;    /* the creator's f registers */
    fp_forget(p);
}

/* enter handler h for sig: the whole frame, f registers included, at
 * sp (16-aligned), above it the signal mask to restore (a word), the
 * call to make again (rs: its number, 0 none) and the siginfo; a0 = sig, a1 = &siginfo, a2 = a context of 0. The handler
 * returns into the process's trampoline (libc's __sigtramp), which calls
 * sigreturn with sp back at the frame. It starts with fresh f
 * registers. -1: the stack cannot take it. */
#define SIW ((long)((sizeof(struct ksiginfo) + WORD - 1) / WORD))
int arch_sig_push(struct proc *p, int sig, long h, long mask, long rs, struct ksiginfo *si)
{
    long sp = (p->tf[TF_SP] - (TF_WORDS + 2 + SIW) * WORD) / 16 * 16;
    long sv = sp + (TF_WORDS + 2) * WORD, extra[2] = { mask, rs };
    p->tf[0] = 0;                     /* x0, not the hart's struct, on the user's stack */
    if (copyout(p, sp, (char *)p->tf, TF_WORDS * WORD) < 0 ||
        copyout(p, sp + TF_WORDS * WORD, (char *)extra, sizeof extra) < 0 ||
        copyout(p, sv, (char *)si, sizeof *si) < 0) return -1;
    p->tf[TF_SP] = sp;
    p->tf[TF_A0] = sig;
    p->tf[TF_A0 + 1] = sv;
    p->tf[TF_A0 + 2] = 0;
    p->tf[TF_RA] = p->tg->sigtramp;
    p->tf[TF_PC] = h;
    p->tf[TF_ST] = SSTATUS_SPIE + SSTATUS_FS_INITIAL;
    fp_fresh(p);
    return 0;
}

/* sigreturn: the frame is at sp, the mask and rs above it. sstatus
 * never comes from user memory; the f registers and fcsr do */
int arch_sig_pop(struct proc *p, long *mask, long *rs)
{
    long saved[TF_WORDS + 2];
    if (copyin(p, (char *)saved, p->tf[TF_SP], (TF_WORDS + 2) * WORD) < 0) return -1;
    *mask = saved[TF_WORDS];
    *rs = saved[TF_WORDS + 1];
    for (int i = 1; i <= TF_PC; i++) p->tf[i] = saved[i];
    for (int i = TF_FCSR; i < TF_WORDS; i++) p->tf[i] = saved[i];
    p->tf[TF_ST] = SSTATUS_SPIE + SSTATUS_FS_CLEAN;
    fp_forget(p);
    return 0;
}

/* a core dump's registers: pc, status, and x0..x31, f0..f31, fcsr
 * (CORE_NREGS) */
void arch_core_regs(struct proc *p, long *pc, long *st, long *regs)
{
    *pc = p->tf[TF_PC];
    *st = p->tf[TF_ST];
    for (int i = 0; i < TF_NREGS; i++) regs[i] = p->tf[i];
    regs[0] = 0;                      /* x0 (the slot holds the hart's struct) */
    for (int i = 0; i < 32; i++) regs[TF_NREGS + i] = p->tf[TF_F0 + i];
    regs[TF_NREGS + 32] = p->tf[TF_FCSR];
}

/* trc's runtime helper on trivm (C's &); sysfile.c calls it by name */
long __and(long a, long b) { return a & b; }

#endif
