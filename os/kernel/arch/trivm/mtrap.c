/* mtrap.c - trivm's side of traps and the system call ABI (docs/ARCH.md
 * step B4; docs/OS.md "Exceptions and the trap frame"). entry.tas saves
 * the user registers into struct proc's tf[] (machine.h's TF_* slots)
 * and restores them; this file is the rest that knows the frame and
 * ESTAT: whether an interrupt came from user mode, the frames of a
 * forked process, an exec'd program and a new thread, the signal frame
 * on the user stack and sigreturn, and the registers of a core dump.
 * The system call's number, arguments, result and restart are
 * machine.h macros. */
#include "../../kernel.h"

#ifdef __trivm__

/* ESTAT = nz + 3 umode + 9 ie, nz a balanced trit: did the interrupt
 * come from user mode? */
int arch_irq_from_user(void)
{
    long st = arch_trap_status(), nz = st % 3;
    if (nz == 2) nz = -1;
    if (nz == -2) nz = 1;
    return (st - nz) / 3 % 3 == 1;
}

/* fork: the child has the parent's registers and sees 0 */
void arch_fork_frame(struct proc *child, struct proc *parent)
{
    kmemcpy((char *)child->tf, (char *)parent->tf, sizeof(parent->tf));
    child->tf[TF_A1] = 0;
}

/* exec: a fresh frame, entering the program at pc with stack sp */
void arch_exec_frame(struct proc *p, long pc, long sp)
{
    kmemset((char *)p->tf, 0, sizeof(p->tf));
    p->tf[TF_SP] = sp;
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = ESTAT_USER;
}

/* a new thread (a copy of its creator): starts at pc with stack sp and
 * no frame to return to */
void arch_thread_frame(struct proc *p, long pc, long sp)
{
    p->tf[TF_A1] = 0;
    p->tf[TF_SP] = sp;
    p->tf[TF_FP] = 0;
    p->tf[TF_LR] = 0;                 /* the entry must not return */
    p->tf[TF_PC] = pc;
    p->tf[TF_ST] = ESTAT_USER;
}

/* a handler's frame on the user stack, from the new sp up: its three
 * arguments (the signal, &siginfo, a context of 0), the trap frame, the
 * mask to put back, the call to make again (rs: its number, 0 none),
 * the siginfo. The handler returns to the trampoline with sp at the
 * first argument */
#define SIW ((long)((sizeof(struct ksiginfo) + WORD - 1) / WORD))
int arch_sig_push(struct proc *p, int sig, long h, long mask, long rs, struct ksiginfo *si)
{
    long sp = p->tf[TF_SP] - (3 + TF_WORDS + 2 + SIW) * WORD;
    long fr = sp + 3 * WORD, sv = fr + (TF_WORDS + 2) * WORD;
    long args[3] = { sig, sv, 0 }, extra[2] = { mask, rs };
    if (copyout(p, fr, (char *)p->tf, TF_WORDS * WORD) < 0 ||
        copyout(p, fr + TF_WORDS * WORD, (char *)extra, sizeof extra) < 0 ||
        copyout(p, sv, (char *)si, sizeof *si) < 0 ||
        copyout(p, sp, (char *)args, sizeof args) < 0)
        return -1;
    p->tf[TF_SP] = sp;
    p->tf[TF_A1] = sig;
    p->tf[TF_A2] = sv;
    p->tf[TF_A3] = 0;
    p->tf[TF_LR] = p->tg->sigtramp;
    p->tf[TF_PC] = h;
    return 0;
}

/* sigreturn: the frame sits three words above sp (above the
 * arguments), the mask and rs above it. Of ESTAT only the flag comes
 * back; -1: it cannot be read */
int arch_sig_pop(struct proc *p, long *mask, long *rs)
{
    long saved[TF_WORDS + 2];
    long sp = p->tf[TF_SP];
    if (copyin(p, (char *)saved, sp + 3 * WORD, (TF_WORDS + 2) * WORD) < 0) return -1;
    *mask = saved[TF_WORDS];
    *rs = saved[TF_WORDS + 1];
    long nz = saved[TF_ST] - ESTAT_USER;                       /* keep only the flag */
    if (nz < -1 || nz > 1) nz = 0;
    for (int i = 1; i < TF_PC + 1; i++) p->tf[i] = saved[i];   /* r1..pc */
    p->tf[TF_ST] = ESTAT_USER + nz;
    return 0;
}

/* a core dump's registers: pc, status, and r0..r26 (CORE_NREGS) into regs */
void arch_core_regs(struct proc *p, long *pc, long *st, long *regs)
{
    *pc = p->tf[TF_PC];
    *st = p->tf[TF_ST];
    for (int i = 0; i < TF_NREGS; i++) regs[i] = p->tf[i];
}

#endif
