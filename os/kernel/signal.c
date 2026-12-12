/* signal.c - POSIX-style signals.
 *
 * A pending signal is acted on when the process is about to return to
 * user mode (trap() calls deliver_signals). A user handler runs on the
 * user stack: the kernel saves the trap frame there, pushes the signal
 * number as the handler's argument and points lr at the trampoline the
 * C library registered (it executes TRAP 36, sigreturn). The frame
 * also holds the thread's signal mask, which sigreturn puts back.
 * A call that sleeps restarts, because its pc still points at the
 * TRAP. A handler without SA_RESTART makes it return EINTR instead (it
 * had done nothing before it slept: docs/OS.md "Blocking = restart");
 * poll, msleep, pause, sigsuspend and an open waiting on a FIFO return
 * EINTR whatever the flags (POSIX's nanosleep and poll; fifo.c), and
 * exec and the thread calls always restart. pause and sigsuspend end
 * only for a handler: a signal that is ignored or stops the process
 * leaves them waiting (sigctl.c).
 *
 * Each pending signal keeps its siginfo (who sent it, why); the handler
 * gets a copy on its stack. While it runs, its signal (unless
 * SA_NODEFER) and its sa_mask are blocked too; sigreturn puts the mask
 * back. A fault (SIGSEGV, SIGBUS, SIGFPE, SIGILL) goes to a handler
 * when there is one and the signal is not blocked; else it ends the
 * process as before (trap.c).
 */
#include "kernel.h"

static int default_ignore(int sig) { return sig == SIGCHLD || sig == SIGCONT || sig == SIGWINCH; }

/* the thread blocks sig (sigctl.c sets the mask; SIGKILL and SIGSTOP never are) */
static int sig_blocked(struct proc *p, int sig) { return p->sigmask[sig] && sig != SIGKILL && sig != SIGSTOP; }

static int stop_sig(int sig) { return sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU; }

/* a stop signal's default action (job control, proc.c): SIGTSTP, SIGTTIN
 * and SIGTTOU do nothing to an orphaned process group */
static void stop_default(struct proc *p, int sig)
{
    if (sig == SIGSTOP || !pgrp_orphaned(p->pgid)) group_stop(p, sig);
}

/* SIGCONT discards pending stops, a stop signal a pending SIGCONT */
static void discard(struct tgroup *g, int sig)
{
    for (int i = 0; i < nprocs; i++)
        for (int s = 1; PROC_AT(i).tg == g && s < NSIG; s++)
            if (sig == SIGCONT ? stop_sig(s) : s == SIGCONT) PROC_AT(i).sigpend[s] = 0;
}

/* a signal for a process goes to one of its threads: the leader while
 * it runs and does not block it, else the first thread that stays and
 * does not, else the leader or the first that stays */
static struct proc *sig_target(struct proc *p, int sig)
{
    struct tgroup *g = p->tg;
    struct proc *lead = find_pid(p->pid), *any = 0;
    if (lead && (lead->tg != g || lead->state == P_ZOMBIE || lead->tkill)) lead = 0;
    if (lead && !sig_blocked(lead, sig)) return lead;
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).tg == g && PROC_AT(i).state != P_ZOMBIE && PROC_AT(i).state != P_UNUSED && !PROC_AT(i).tkill) {
            if (!sig_blocked(&PROC_AT(i), sig)) return &PROC_AT(i);
            if (!any) any = &PROC_AT(i);
        }
    return lead ? lead : any ? any : p;
}

static void sig_deliver(struct proc *p, int sig, int code, long pid, long uid, long addr, int status, int thread);

void send_sig_info(struct proc *p, int sig, int code, long pid, long uid, long addr, int status)
{
    if (sig <= 0 || sig >= NSIG || p->state == P_UNUSED || !p->tg || p->kfn) return;
    sig_deliver(sig_target(p, sig), sig, code, pid, uid, addr, status, 0);
}

/* the signal for thread p itself (tkill), or for the one sig_target chose */
static void sig_deliver(struct proc *p, int sig, int code, long pid, long uid, long addr, int status, int thread)
{
    if (p->state == P_ZOMBIE) return;
    if (sig == SIGCONT || stop_sig(sig)) discard(p->tg, sig);
    if (sig == SIGCONT) group_cont(p);  /* even when ignored or caught */
    if (sig != SIGKILL && p->tg->sighand[sig] == SIG_IGN_K) return;
    if (sig != SIGKILL && p->tg->sighand[sig] == SIG_DFL_K && default_ignore(sig)) return;
    if (p->pid == 1 && p->tg->sighand[sig] == SIG_DFL_K) return;   /* init survives */
    if (stop_sig(sig) && p->tg->sighand[sig] == SIG_DFL_K && !sig_blocked(p, sig)) {
        stop_default(p, sig);          /* now: a sleeper stays asleep */
        return;
    }
    if (!p->sigpend[sig]) p->sigthr[sig] = (char)thread;   /* a process's signal stays the process's */
    if (!p->sigpend[sig]) {            /* a signal does not queue: the first one's info stays */
        struct ksiginfo *si = &p->siginfo[sig];
        kmemset((char *)si, 0, sizeof *si);
        si->signo = sig;
        si->code = code;
        si->pid = pid;
        si->uid = uid;
        si->addr = addr;
        si->status = status;
    }
    p->sigpend[sig] = 1;
    p->sigmaybe = 1;
    if (sig == SIGKILL) p->killed = SIGKILL;
    if (p->state == P_SLEEPING && !sig_blocked(p, sig)) {   /* a blocked one waits for its unblocking */
        if (p->chan == -2) {           /* msleep's (trap.c): it returns what was left */
            long left = p->wake - clock_ms();
            p->sigcut = left > 0 ? left : 1;
        }
        p->state = P_RUNNABLE;
        p->wake = 0;
    }
}

void send_sig(struct proc *p, int sig) { send_sig_info(p, sig, SI_KERNEL, 0, 0, 0, 0); }

/* a signal the thread brought on itself (SIGPIPE from its write): for
 * that thread, whose mask decides, not for any thread of its process */
void send_sig_self(int sig)
{
    if (sig <= 0 || sig >= NSIG || !cur->tg || cur->kfn) return;
    sig_deliver(cur, sig, SI_KERNEL, 0, 0, 0, 0, 1);
}

/* SIGCHLD for child's exit, stop or continue; not for a stop or
 * continue when the parent asked so (SA_NOCLDSTOP) */
void send_sigchld(struct proc *child, int code, int status)
{
    struct proc *parent = find_pid(child->ppid);
    if (!parent || !parent->tg) return;
    wakeup((long)parent->tg);
    if ((code == CLD_STOPPED || code == CLD_CONTINUED) && sig_bit(parent->tg->sigaflags[SIGCHLD], SAB_NOCLDSTOP)) return;
    send_sig_info(parent, SIGCHLD, code, child->pid, child->ruid, 0, status);
}

int do_kill(int pid, int sig)
{
    if (sig < 0 || sig >= NSIG) return -EINVAL;
    if (pid > 0) {
        struct proc *p = find_pid(pid);
        if (!p || (p->state == P_ZOMBIE && !p->tg) || !jail_sees(p)) return -ESRCH;   /* a leader gone, threads left: alive */
        if (p->pid == 1 && sig == SIGKILL) return -EPERM;
        if (cur->uid != 0 && p->ruid != cur->ruid) return -EPERM;
        if (sig) send_sig_info(p, sig, SI_USER, cur->pid, cur->ruid, 0, 0);
        return 0;
    }
    int pgid = pid == 0 ? cur->pgid : -pid, n = 0;
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state == P_UNUSED || p->state == P_ZOMBIE || p->pid == 1 || !jail_sees(p)) continue;
        if (pid == -1 ? p == cur : p->pgid != pgid) continue;
        if (cur->uid != 0 && p->ruid != cur->ruid) continue;
        if (sig) send_sig_info(p, sig, SI_USER, cur->pid, cur->ruid, 0, 0);
        n++;
    }
    return n ? 0 : -ESRCH;
}

void kill_pgrp(int pgid, int sig) { do_kill(-pgid, sig); }

/* tkill(tid, sig): a signal for one thread of the caller's own process
 * (pthread_kill), not for the process: Linux's tgkill with the caller's
 * group. A thread that has ended is ESRCH. */
int do_tkill(int tid, int sig)
{
    if (sig < 0 || sig >= NSIG) return -EINVAL;
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state == P_UNUSED || p->state == P_ZOMBIE || p->tg != cur->tg || p->tid != tid || p->tkill) continue;
        if (sig) sig_deliver(p, sig, SI_TKILL, cur->pid, cur->ruid, 0, 0, 1);
        return 0;
    }
    return -ESRCH;
}

/* does a handler with flags fl end call num, asleep, with EINTR? exec
 * and the thread calls restart always; poll always ends; msleep is
 * deliver_signals' own case (its sleep follows the call). fork retries
 * after a stop overtook its copy; it never waits */
static int interrupts(long num, long fl)
{
    if (num == 2 || num == 8 || (num >= 71 && num <= 75)) return 0;   /* fork's retry after a stop too */
    if (num == 39) return 1;
    return !sig_bit(fl, SAB_RESTART);
}

/* a fault's signal for the thread that faulted: 1 when a handler will
 * take it (trap.c then returns to it), 0 when it is ignored, default or
 * blocked, and the fault ends the process */
int sig_fault(int sig, int code, long addr)
{
    long h = cur->tg->sighand[sig];
    if (h == SIG_DFL_K || h == SIG_IGN_K || sig_blocked(cur, sig)) return 0;
    struct ksiginfo *si = &cur->siginfo[sig];
    kmemset((char *)si, 0, sizeof *si);
    si->signo = sig;
    si->code = code;
    si->addr = addr;
    cur->sigpend[sig] = 1;
    cur->sigmaybe = 1;
    return 1;
}

/* act on one pending signal; returns 1 when the process exited or stopped */
int deliver_signals(void)
{
    struct proc *p = cur;
    for (int sig = 1; sig < NSIG; sig++) {
        if (!p->sigpend[sig] || sig_blocked(p, sig)) continue;
        p->sigpend[sig] = 0;
        long h = sig == SIGKILL ? SIG_DFL_K : p->tg->sighand[sig];
        if (h == SIG_IGN_K) continue;
        if (h == SIG_DFL_K) {
            if (default_ignore(sig) || p->pid == 1) continue;
            if (stop_sig(sig)) {           /* it was blocked when it came */
                stop_default(p, sig);
                if (p->tg->stopped) return 1;
                continue;
            }
            if (sig_core(sig)) {
                char *core = core_dump(sig, 0, 0);
                if (core) {
                    kprintf("%s[%d]: signal %d, core dumped to %s\n", p->name, p->pid, sig, core);
                    do_exit(-(sig + 128));            /* +128: core dumped */
                    return 1;
                }
            }
            do_exit(-sig);
            return 1;
        }
        long fl = p->tg->sigaflags[sig], am = p->tg->sigamask[sig];
        struct ksiginfo si = p->siginfo[sig];
        if (p->fifo_ip || p->sus || (p->restart && interrupts(p->sysnum, fl))) {   /* EINTR (above) */
            fifo_cancel(p);
            p->lkwait = 0;              /* F_SETLKW's wait is over (flock.c) */
            arch_unrestart(p->tf);
            p->restart = 0;
            arch_sysret(p->tf, -EINTR);
        } else if (p->sigcut) {         /* msleep woken early: the ms left, not 0 */
            arch_sysret(p->tf, p->sigcut);
            p->sigcut = 0;
        }
        if (p->sus) { sig_setmask(p, p->sus_old); p->sus = 0; }   /* sigsuspend's mask ends: the handler runs with the old one */
        /* a call to make again after the handler (SA_RESTART) goes in the
         * frame, not in the thread: another signal while the handler
         * runs must not take the handler's registers for that call's */
        long rs = p->restart ? p->sysnum : 0;
        if (arch_sig_push(p, (int)sig, h, sig_maskword(p), rs, &si) < 0) {   /* mtrap.c */
            kprintf("%s[%d]: bad stack for signal %d\n", p->name, p->pid, sig);
            do_exit(-SIGSEGV);
            return 1;
        }
        p->restart = 0;
        for (int s = 1; s < NSIG; s++)  /* blocked while it runs; sigreturn puts the mask back */
            if (s != SIGKILL && s != SIGSTOP && (sig_bit(am, s) || (s == sig && !sig_bit(fl, SAB_NODEFER))))
                p->sigmask[s] = 1;
        if (sig_bit(fl, SAB_RESETHAND)) {
            p->tg->sighand[sig] = SIG_DFL_K;
            p->tg->sigaflags[sig] = p->tg->sigamask[sig] = 0;
        }
        arch_pt_load(p->tg->pt);
        return 0;
    }
    return 0;
}

/* Every system call and trap asks this on the way out, and the walk
 * over NSIG entries was a quarter of a getppid() (the kernel profile
 * on trivm). sigmaybe is set wherever a signal becomes pending (the two
 * writes of 1 to sigpend above; a thread's copy of its creator carries
 * it along with sigpend, then both are cleared or it costs one walk),
 * so 0 means none is; the walk clears it when it finds none pending,
 * blocked or not. */
int sig_pending(struct proc *p)
{
    if (!p->sigmaybe) return 0;
    int any = 0;
    for (int sig = 1; sig < NSIG; sig++)
        if (p->sigpend[sig]) {
            if (!sig_blocked(p, sig)) return 1;
            any = 1;
        }
    if (!any) p->sigmaybe = 0;
    return 0;
}

/* set sig's action; SIG_IGN discards the signal where it is pending,
 * blocked or not (POSIX). A default action that ignores does not */
static void set_action(long sig, long handler, long mask, long flags, long tramp)
{
    struct tgroup *g = cur->tg;
    g->sighand[sig] = handler;
    g->sigamask[sig] = mask;
    g->sigaflags[sig] = flags;
    if (handler != SIG_DFL_K && handler != SIG_IGN_K) g->sigtramp = tramp;
    if (handler == SIG_IGN_K)
        for (int i = 0; i < nprocs; i++) if (PROC_AT(i).tg == g) PROC_AT(i).sigpend[sig] = 0;
}

/* the old call (35), kept for programs linked before 97: sigaction(sig,
 * handler, trampoline) -> the previous handler; it restarts calls and
 * blocks nothing, as every handler did then */
long sys_sigaction(long sig, long handler, long tramp)
{
    if (sig <= 0 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) return -EINVAL;
    long old = cur->tg->sighand[sig];
    set_action(sig, handler, 0, SA_RESTART + SA_NODEFER, tramp);
    return old;
}

/* sigaction(sig, act, old) (97): act and old point at { handler, mask,
 * flags, trampoline } words; either may be 0. Reading changes nothing */
long sys_sigaction2(long sig, long act, long old)
{
    long a[4], o[4];
    if (sig <= 0 || sig >= NSIG) return -EINVAL;
    if (act && (sig == SIGKILL || sig == SIGSTOP)) return -EINVAL;
    if (act && copyin(cur, (char *)a, act, sizeof a) < 0) return -EFAULT;
    struct tgroup *g = cur->tg;
    o[0] = g->sighand[sig];
    o[1] = g->sigamask[sig];
    o[2] = g->sigaflags[sig];
    o[3] = g->sigtramp;
    if (old && copyout(cur, old, (char *)o, sizeof o) < 0) return -EFAULT;
    if (act) set_action(sig, a[0], a[1], a[2], a[3]);
    return 0;
}

/* sigreturn: the registers the handler interrupted, and the signal mask
 * from before it (mtrap.c) */
long sys_sigreturn(void)
{
    long m, rs;
    if (arch_sig_pop(cur, &m, &rs) < 0) { do_exit(-SIGSEGV); return 0; }
    sig_setmask(cur, m);
    if (rs > 0 && rs < 1000) {          /* the interrupted call is made again, as after a sleep */
        cur->restart = 1;
        cur->sysnum = rs;
    }
    return 0;
}

void sig_exec_reset(struct proc *p)
{
    for (int s = 0; s < NSIG; s++) {
        if (p->tg->sighand[s] != SIG_IGN_K) p->tg->sighand[s] = SIG_DFL_K;
        p->tg->sigamask[s] = p->tg->sigaflags[s] = 0;
    }
}
