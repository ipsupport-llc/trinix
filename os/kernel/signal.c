/* signal.c - POSIX-style signals.
 *
 * A pending signal is acted on when the process is about to return to
 * user mode (trap() calls deliver_signals). A user handler runs on the
 * user stack: the kernel saves the trap frame there, pushes the signal
 * number as the handler's argument and points lr at the trampoline the
 * C library registered (it executes TRAP 36, sigreturn). The frame
 * also holds the thread's signal mask, which sigreturn puts back.
 * Interrupted blocking calls restart, because their pc still points at
 * the TRAP; but an open waiting on a FIFO returns EINTR (fifo.c), as
 * pause and sigsuspend do. Those two end only for a handler: a signal
 * that is ignored or stops the process leaves them waiting (sigctl.c).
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
    for (int i = 0; i < NPROC; i++)
        for (int s = 1; proc[i].tg == g && s < NSIG; s++)
            if (sig == SIGCONT ? stop_sig(s) : s == SIGCONT) proc[i].sigpend[s] = 0;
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
    for (int i = 0; i < NPROC; i++)
        if (proc[i].tg == g && proc[i].state != P_ZOMBIE && proc[i].state != P_UNUSED && !proc[i].tkill) {
            if (!sig_blocked(&proc[i], sig)) return &proc[i];
            if (!any) any = &proc[i];
        }
    return lead ? lead : any ? any : p;
}

void send_sig(struct proc *p, int sig)
{
    if (sig <= 0 || sig >= NSIG || p->state == P_UNUSED || !p->tg) return;
    p = sig_target(p, sig);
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
    p->sigpend[sig] = 1;
    if (sig == SIGKILL) p->killed = SIGKILL;
    if (p->state == P_SLEEPING && !sig_blocked(p, sig)) {   /* a blocked one waits for its unblocking */
        p->state = P_RUNNABLE;
        p->wake = 0;
    }
}

int do_kill(int pid, int sig)
{
    if (sig < 0 || sig >= NSIG) return -EINVAL;
    if (pid > 0) {
        struct proc *p = find_pid(pid);
        if (!p || (p->state == P_ZOMBIE && !p->tg)) return -ESRCH;   /* a leader gone, threads left: alive */
        if (p->pid == 1 && sig == SIGKILL) return -EPERM;
        if (cur->uid != 0 && p->ruid != cur->ruid) return -EPERM;
        if (sig) send_sig(p, sig);
        return 0;
    }
    int pgid = pid == 0 ? cur->pgid : -pid, n = 0;
    for (int i = 0; i < NPROC; i++) {
        struct proc *p = &proc[i];
        if (p->state == P_UNUSED || p->state == P_ZOMBIE || p->pid == 1) continue;
        if (pid == -1 ? p == cur : p->pgid != pgid) continue;
        if (cur->uid != 0 && p->ruid != cur->ruid) continue;
        if (sig) send_sig(p, sig);
        n++;
    }
    return n ? 0 : -ESRCH;
}

void kill_pgrp(int pgid, int sig) { do_kill(-pgid, sig); }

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
        if (p->fifo_ip || p->sus) {    /* an open waiting on a FIFO (undone: fifo.c), sigsuspend, pause: EINTR */
            fifo_cancel(p);
            arch_unrestart(p->tf);
            p->restart = 0;
            arch_sysret(p->tf, -EINTR);
        }
        if (p->sus) { sig_setmask(p, p->sus_old); p->sus = 0; }   /* sigsuspend's mask ends: the handler runs with the old one */
        if (arch_sig_push(p, (int)sig, h, sig_maskword(p)) < 0) {   /* mtrap.c */
            kprintf("%s[%d]: bad stack for signal %d\n", p->name, p->pid, sig);
            do_exit(-SIGSEGV);
            return 1;
        }
        arch_pt_load(p->tg->pt);
        return 0;
    }
    return 0;
}

int sig_pending(struct proc *p)
{
    for (int sig = 1; sig < NSIG; sig++) if (p->sigpend[sig] && !sig_blocked(p, sig)) return 1;
    return 0;
}

/* sigaction(sig, handler, trampoline) -> previous handler. SIG_IGN
 * discards the signal where it is pending, blocked or not (POSIX). A
 * default action that ignores does not: libc reads a handler by setting
 * SIG_DFL for a moment (os/lib/signal.c) */
long sys_sigaction(long sig, long handler, long tramp)
{
    if (sig <= 0 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) return -EINVAL;
    long old = cur->tg->sighand[sig];
    cur->tg->sighand[sig] = handler;
    if (handler != SIG_DFL_K && handler != SIG_IGN_K) cur->tg->sigtramp = tramp;
    if (handler == SIG_IGN_K)
        for (int i = 0; i < NPROC; i++) if (proc[i].tg == cur->tg) proc[i].sigpend[sig] = 0;
    return old;
}

/* sigreturn: the registers the handler interrupted, and the signal mask
 * from before it (mtrap.c) */
long sys_sigreturn(void)
{
    long m;
    if (arch_sig_pop(cur, &m) < 0) do_exit(-SIGSEGV);
    else sig_setmask(cur, m);
    return 0;
}

void sig_exec_reset(struct proc *p)
{
    for (int s = 0; s < NSIG; s++)
        if (p->tg->sighand[s] != SIG_IGN_K) p->tg->sighand[s] = SIG_DFL_K;
}
