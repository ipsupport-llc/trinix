/* thread.c - threads and futexes (docs/OS.md "Threads").
 *
 * A thread is a proc slot whose tgroup (address space, files, working
 * directory, signal handlers) is shared with the other threads of its
 * process. Each thread has its own trap frame, tid, signal pending set
 * and sleep state; the kernel stack belongs to the hart, as for any
 * process. The group's memory and files go away with its last thread
 * (proc.c thread_leave), so no thread can run on a freed address space.
 *
 * Futexes are keyed by the physical address of the user word and use
 * the restart model: WAIT compares the word and sleeps under the big
 * lock, so a WAKE that follows a store to the word cannot be lost.
 */
#include "kernel.h"

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
#define FUTEX_CANCEL 128               /* or'ed into WAIT: a cancellation point (cond_wait, join, sem_wait) */
#define ETIMEDOUT 110

/* make p leave: it acts on it at its next way through trap() */
void thread_kill(struct proc *p)
{
    p->tkill = 1;
    if (p->state == P_SLEEPING) {
        p->state = P_RUNNABLE;
        p->wake = 0;
    }
    ipi_thread(p);
}

/* the other threads of the caller's process leave (exit, exec) */
void group_kill(void)
{
    for (int i = 0; i < nprocs; i++) {
        struct proc *q = &PROC_AT(i);
        if (q != cur && q->tg == cur->tg && q->state != P_UNUSED && q->state != P_ZOMBIE) thread_kill(q);
    }
}

/* exec in a threaded process: the others leave first. 1 when the
 * caller is alone (and now the leader, tid = pid), 0 when it slept
 * (the call is restarted when the last other thread has left). */
int threads_alone(void)
{
    struct tgroup *g = cur->tg;
    if (g->nthreads > 1) {
        group_kill();
        sleep_on((long)&g->nthreads);
        return 0;
    }
    if (cur->tid != cur->pid) {        /* take over the leader's slot, a zombie now */
        struct proc *lead = find_pid(cur->pid);
        if (lead) {
            lead->state = P_UNUSED;
            lead->pid = 0;
            lead->tg = 0;
        }
        cur->tid = cur->pid;
    }
    return 1;
}

/* ids, process group, session, terminal and umask are per process:
 * after a change by one thread the others get the same values */
void group_sync(struct proc *p)
{
    for (int i = 0; i < nprocs; i++) {
        struct proc *q = &PROC_AT(i);
        if (q == p || q->tg != p->tg || q->state == P_UNUSED) continue;
        q->uid = p->uid; q->gid = p->gid; q->ruid = p->ruid; q->rgid = p->rgid;
        q->suid = p->suid; q->sgid = p->sgid; q->umask = p->umask;
        q->pgid = p->pgid; q->sid = p->sid; q->ctty = p->ctty;
        q->nocore = p->nocore; q->ppid = p->ppid;
    }
}

/* thread_create(pc, sp, ctid): a thread of the caller's process that
 * starts at pc with stack sp; the new tid is stored at ctid (when not
 * 0) before it runs, and that word is cleared and woken when it ends */
static long thread_create(long pc, long sp, long ctid)
{
    if (pc <= 0 || pc % INSN_ALIGN || sp <= 0 || sp % WORD || sp > USTACK_TOP) return -EINVAL;
    if (cur->tkill || cur->tg->exiting) return -EAGAIN;     /* the process is ending */
    struct proc *np = proc_alloc();
    if (!np) return -EAGAIN;
    int tid = np->tid;                   /* the user's tid is an int */
    if (ctid && copyout(cur, ctid, (char *)&tid, sizeof tid) < 0) {
        np->state = P_UNUSED;
        np->pid = 0;
        return -EFAULT;
    }
    char *ks = np->kstack;               /* the slot's own: kept */
    long kc[KCTX_WORDS];
    kmemcpy((char *)kc, (char *)np->kctx, sizeof kc);
    int s1 = np->slot1;
    kmemcpy((char *)np, (char *)cur, sizeof(struct proc));
    np->slot1 = s1;
    np->kstack = ks;
    kmemcpy((char *)np->kctx, (char *)kc, sizeof kc);
    np->tid = (int)tid;
    np->ctid = ctid;
    np->state = P_SLEEPING;
    np->killed = np->tkill = np->fwoken = 0;
    np->cancel = 0;
    np->exitcode = 0;
    np->chan = -1;
    np->wake = np->alarm_at = np->alarm_itv = np->cputicks = 0;
    np->sus = 0;                         /* the mask itself is inherited */
    np->restart = np->timedout = 0;
    np->atbase = 0;
    np->fifo_ip = 0;
    for (int s = 0; s < NSIG; s++) np->sigpend[s] = np->sigthr[s] = 0;
    arch_thread_frame(np, pc, sp);
    cur->tg->nthreads++;
    np->state = P_RUNNABLE;
    return tid;
}

/* the physical address of a user futex word, an int (as on Linux; a
 * word on trivm, 4 bytes on riscv64): the futex key. A page still shared
 * after a fork (copy-on-write, mem.c) is copied first, as for a write,
 * so the key is this process's own page and not its parent's or child's;
 * a copy made later moves the sleepers along (cow_fault). A read-only
 * page keeps its address. */
static long futex_key(struct proc *p, long va)
{
    if (va <= 0 || va % (long)sizeof(int)) return -EINVAL;
    long pa = va2pa(p, va, 1);
    if (pa < 0) pa = va2pa(p, va, 0);
    return pa < 0 ? -EFAULT : pa;
}

static long futex_wake(long pa, long n)
{
    long k = 0;
    for (int i = 0; i < nprocs && k < n; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state != P_SLEEPING || p->chan != pa) continue;
        p->state = P_RUNNABLE;
        p->fwoken = 1;
        k++;
    }
    return k;
}

void futex_wake_va(long va, long n)
{
    long pa = futex_key(cur, va);
    if (pa > 0) futex_wake(pa, n);
}

/* futex(addr, op, val, timeout_ms) */
static long sys_futex(long va, long op, long val, long tmo)
{
    long pa = futex_key(cur, va);
    if (pa < 0) return pa;
    op &= ~FUTEX_CANCEL;                 /* trap.c's cancellation check has seen it */
    if (op == FUTEX_WAKE) return futex_wake(pa, val);
    if (op != FUTEX_WAIT) return -EINVAL;
    if (restarted) {                   /* the TRAP again, after a sleep */
        if (cur->fwoken) { cur->fwoken = 0; return 0; }
        if (cur->timedout) return -ETIMEDOUT;
        return -EINTR;                 /* a signal: the caller looks again */
    }
    cur->fwoken = 0;
    /* the int as it is now (the lock is held, so no wake can come between
     * this look and the sleep): where an int is a word (trivm), read with
     * CAS, as a word is three tryte stores to the other harts; a 4-byte
     * int (riscv64) is read whole by a plain load */
    long now = sizeof(int) == WORD ? arch_cas((long *)P2V(pa), val, val) : *(volatile int *)P2V(pa);
    if (now != (int)val) return -EAGAIN;
    if (tmo > 0) cur->wake = clock_ms() + tmo;
    sleep_on(pa);
    return 0;
}

/* Cancellation (pthread_cancel, deferred): a request marks the thread
 * and wakes it if it sleeps; a system call that is a cancellation point
 * returns ECANCELED at its entry while the mark is there and the thread
 * has not disabled it (trap.c cancel_point), and on the restart model
 * that entry comes again after every sleep, so there is no window
 * between a check and the sleep. A call that is not one (a mutex's
 * futex wait) sleeps again. libc turns ECANCELED into the exit. */
static long thread_cancel(int tid)
{
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state == P_UNUSED || p->state == P_ZOMBIE || p->tg != cur->tg || p->tid != tid || p->tkill) continue;
        p->cancel |= 1;
        if (p->state == P_SLEEPING && !(p->cancel & 2)) {
            if (p->chan == -2) arch_sysret(p->tf, -ECANCELED);   /* msleep: its call is over */
            p->state = P_RUNNABLE;
            p->wake = 0;
        }
        return 0;
    }
    return -ESRCH;
}

/* cur->cancel: 1 asked, 2 disabled, 4 asynchronous.
 * cancel_ctl(0, 1 or 0): disable or enable, the old state back (1
 * disabled); cancel_ctl(1, 0): ECANCELED if a request waits and is
 * enabled (pthread_testcancel); cancel_ctl(2, 1 or 0): asynchronous
 * (cancelled at any next system call) or deferred */
static long cancel_ctl(long op, long arg)
{
    if (op == 0) {
        long old = (cur->cancel & 2) != 0;
        cur->cancel = (cur->cancel & ~2) | (arg ? 2 : 0);
        return old;
    }
    if (op == 1) return (cur->cancel & 3) == 1 ? -ECANCELED : 0;
    if (op == 2) { cur->cancel = (cur->cancel & ~4) | (arg ? 4 : 0); return 0; }
    return -EINVAL;
}

/* guard(va, on): on, the page at va is unmapped (an access faults);
 * off, it is mapped again, zeroed. For thread stacks in the heap. */
static long sys_guard(long va, long on)
{
    struct tgroup *g = cur->tg;
    if (va % PAGE || va < g->heap_lo || va + PAGE > g->brk) return -EINVAL;
    if (on) {
        uvm_unmap(cur, va, va + PAGE);
        tlb_shootdown(g);
        return 0;
    }
    return uvm_map_zero(cur, va, va + PAGE) < 0 ? -ENOMEM : 0;
}

long sys_thread(long num, long a1, long a2, long a3)
{
    switch (num) {
    case 71: return thread_create(a1, a2, a3);
    case 73: return sys_futex(a1, a2, a3, arch_sysarg(cur->tf, 4));
    case 74: return cur->tid;
    case 75: return sys_guard(a1, a2);
    case 106: return thread_cancel((int)a1);
    case 107: return cancel_ctl(a1, a2);
    }
    return -ENOSYS;
}
