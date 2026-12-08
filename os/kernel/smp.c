/* smp.c - several harts (docs/OS.md "SMP").
 *
 * One big kernel lock: a hart takes it when it enters the kernel
 * (smp_enter, from trap) and drops it on the way back to user mode
 * (smp_exit, from trap_return). User code runs on all harts at once;
 * the kernel runs on one at a time, so its data needs no other locks.
 * The lock is taken and released with CAS, which also orders memory
 * between the harts (docs/ISA.md).
 *
 * The globals cur and curtf belong to the hart holding the lock: they
 * are loaded from its slot in cpus[] on entry and saved back on exit.
 * Before the lock, trap_entry touches no kernel data: the trap frame
 * address is in the hart's own SCRATCH1 and each hart has its own
 * kernel stack.
 */
#include "kernel.h"

struct cpu cpus[NCPU];
static void load(long h);
static void save(void);
int this_cpu, ncpu = 1;
/* A ticket lock: a hart takes the next ticket and waits for its turn,
 * so the lock goes round in the order it was asked for. A plain
 * test-and-set lock let a hart that unlocked and locked again at once
 * (the idle loop, woken at once) win every time on a host whose harts
 * run truly in parallel (KVM, multi-threaded TCG): the others spun in
 * bkl_lock forever and the machine stopped at its first login. Only
 * CAS touches the two counters; both only grow. */
static long bkl_next, bkl_turn;
long bkl_owner;                        /* hart + 1 while one holds it (BKL_HELD checks) */
long bkl_since;                        /* when the holder took it (the board's stall check) */
int bkl_pid;                           /* the holder's process then */
static struct proc idle_procs[NCPU];   /* curtf target while a hart idles */

/* TLB shootdown requests, one word per hart: 1 = flush asked */
static long tlb_req[NCPU];

/* with one hart there is nobody to lock out: no CAS at all. A hart
 * waiting for the lock serves shootdown requests: the holder may be
 * waiting for it (see tlb_shootdown). */
void bkl_lock(void)
{
    if (ncpu < 2) return;
    long h = arch_hartid();
#if defined(__riscv) && !defined(__trinix_archcheck__)
    if (rv_board) rv_park_check(h);    /* before a ticket: a parked hart must hold none */
#endif
    long my;
    for (;;) {
        my = arch_cas(&bkl_next, 0, 0);
        if (arch_cas(&bkl_next, my, my + 1) == my) break;
    }
    while (arch_cas(&bkl_turn, 0, 0) != my) {
        if (tlb_req[h]) {
            arch_tlb_flush();  /* writing PTBR flushes the TLB */
            arch_cas(&tlb_req[h], 1, 0);
        }
        for (int i = 0; i < 30; i++) ;     /* back off before looking again */
    }
    bkl_owner = h + 1;
    bkl_since = arch_clock_ms();
    bkl_pid = cur ? cur->pid : -1;
    arch_icache_check(h);              /* code another hart wrote (a module) */
}

/* Mappings of g went away (sbrk shrank, a guard page): every other
 * hart that runs a thread of g flushes its TLB before this returns.
 * Such a hart is in user mode (the IPI brings it into the kernel), or
 * on its way into the kernel; either way it reaches bkl_lock, which
 * serves the request without the lock. The freed frames cannot be
 * reused meanwhile: taking one needs the lock, which the caller holds. */
void tlb_shootdown(struct tgroup *g)
{
    int asked[NCPU];
    arch_pt_load(g->pt);
#ifdef arch_tlb_remote
    long mask = 0;
    for (int h = 0; h < ncpu; h++)
        if (h != this_cpu && cpus[h].online && cpus[h].cur->tg == g) mask |= 1L << h;
    if (arch_tlb_remote(mask)) return;
#endif
    for (int h = 0; h < ncpu; h++) {
        asked[h] = h != this_cpu && cpus[h].online && cpus[h].cur->tg == g;
        if (!asked[h]) continue;
        arch_cas(&tlb_req[h], 0, 1);
        arch_ipi(h);
    }
    for (int h = 0; h < ncpu; h++)
        while (asked[h] && arch_cas(&tlb_req[h], 0, 0) != 0) ;
}

/* bring the hart that runs p (if one does) into the kernel soon */
void ipi_thread(struct proc *p)
{
    for (int h = 0; h < ncpu; h++)
        if (h != this_cpu && cpus[h].online && cpus[h].cur == p) arch_ipi(h);
}

void bkl_unlock(void)
{
    if (ncpu < 2) return;
    /* only the holder moves the turn on: an unlock of a lock this hart
     * does not hold (the old lock took it as a no-op) must not hand a
     * waiter's turn away */
    if (bkl_owner != arch_hartid() + 1) return;
    bkl_owner = 0;
    long t = arch_cas(&bkl_turn, 0, 0);
    arch_cas(&bkl_turn, t, t + 1);         /* the next ticket's turn */
}

void bkl_not_held(char *where)
{
    kprintf("hart %ld in %s without the kernel lock (owner %ld)\n", arch_hartid(), where, bkl_owner - 1);
    panic("kernel lock");
}

/* ---- work without the lock ----
 * Zeroing or copying a page needs no lock when nobody else can reach
 * it: a frame just taken, a buffer with a reference held, a process's
 * own pages. unlocked_begin lets the other harts into the kernel
 * meanwhile; everything the lock holder keeps in globals goes with this
 * hart and comes back in unlocked_end. Between the two: no globals, no
 * calls that touch any (kmemset and kmemcpy are fine). */
void unlocked_begin(struct unlocked *u)
{
    u->on = ncpu > 1;
    if (!u->on) return;
    u->h = this_cpu;
    u->blocked = blocked;
    u->restarted = restarted;
    u->irq_from_user = irq_from_user;
    u->namei_err = namei_err;
    save();
    bkl_unlock();
}

void unlocked_end(struct unlocked *u)
{
    if (!u->on) return;
    bkl_lock();
    load(u->h);
    blocked = u->blocked;
    restarted = u->restarted;
    irq_from_user = u->irq_from_user;
    namei_err = u->namei_err;
}

/* kmemset/kmemcpy of a page or more, with the lock let go meanwhile */
void kzero_unlocked(char *dst, long n)
{
    struct unlocked u;
    unlocked_begin(&u);
    kmemset(dst, 0, n);
    unlocked_end(&u);
}

void kcopy_unlocked(char *dst, char *src, long n)
{
    struct unlocked u;
    if (n < 729) { kmemcpy(dst, src, n); return; }      /* not worth the round trip */
    unlocked_begin(&u);
    kmemcpy(dst, src, n);
    unlocked_end(&u);
}

static void load(long h)
{
    this_cpu = (int)h;
    cur = cpus[h].cur;
    curtf = cpus[h].curtf;
    need_resched = cpus[h].need_resched;
}

static void save(void)
{
    struct cpu *c = &cpus[this_cpu];
    c->cur = cur;
    c->curtf = curtf;
    c->need_resched = need_resched;
}

struct proc *idle_proc(void) { return &idle_procs[this_cpu]; }

void smp_enter(void)
{
    long h = arch_hartid();
    bkl_lock();
    load(h);
}

/* a runnable process nobody runs, and idle harts: wake them */
static void kick_idle(void)
{
    int idle = 0;
    for (int h = 0; h < ncpu; h++)            /* cheap first: is any hart idle? */
        if (h != this_cpu && cpus[h].online && cpus[h].idle) idle = 1;
    if (!idle) return;
    int runnable = 0;
    for (int i = 0; i < NPROC; i++)
        if (proc[i].state == P_RUNNABLE && !proc_parked(&proc[i])) { runnable = 1; break; }
    if (!runnable) return;
    for (int h = 0; h < ncpu; h++)
        if (h != this_cpu && cpus[h].online && cpus[h].idle) arch_ipi(h);
}

/* wakeup() made a thread runnable: an idle hart is told at once (one
 * is enough: it takes the thread, or another runnable one), else the
 * thread waited for some hart's next tick or return to user mode,
 * half a tick on average (iperf3 on the VisionFive 2: thousands of
 * 5-9 ms waits in /proc/stat's wakelat) */
void smp_wake_idle(void)
{
    for (int h = 0; h < ncpu; h++)
        if (h != this_cpu && cpus[h].online && cpus[h].idle) { arch_ipi(h); return; }
}

/* leaving the kernel: returns the trap frame to restore */
long smp_exit(void)
{
    cpus[this_cpu].unlock_ok = 0;      /* a fresh entry starts without it */
    kick_idle();
    save();
    long tf = curtf;
    arch_set_frame(tf);
    bkl_unlock();
    return tf;
}

/* nothing to run: sleep without the lock until an IRQ (the timer, an
 * IPI from a hart that made a process runnable, console input) */
void smp_idle(void)
{
    long h = this_cpu;
    cpus[h].idle = 1;
    arch_pt_idle();                    /* not the last process's table: another hart may free it */
    save();
    bkl_unlock();
    long before = arch_clock_ms();
    arch_wfi();
    long slept = arch_clock_ms() - before;
    bkl_lock();
    load(h);
    cpus[h].idle_ms += slept;
    cpus[h].idle = 0;
}

/* hart 0 at boot, before anything uses cur */
void smp_init(void)
{
    ncpu = (int)bootinfo_nharts();
    if (ncpu > NCPU) ncpu = NCPU;
    if (ncpu < 1) ncpu = 1;
    bkl_lock();          /* kmain's call took nothing (ncpu was 1): take it now */
    for (int h = 0; h < NCPU; h++) {
        cpus[h].cur = &idle_procs[h];
        cpus[h].curtf = (long)idle_procs[h].tf;
    }
    cpus[0].online = 1;
    load(0);
}

/* start the other harts; each comes up in ap_main */
void smp_start(void)
{
    if (ncpu < 2) return;
    kprintf("  %d harts\n", ncpu);
    for (int h = 1; h < ncpu; h++) {
        char *st = frames_alloc(KSTACK_PAGES);
        if (!st) { ncpu = h; break; }
        arch_start_hart(h, (long)st + KSTACK_PAGES * PAGE);
    }
}

/* a started hart (the machine set its stack and trap vector): take the lock,
 * start its timer and look for work; then on to user mode */
void ap_main(void)
{
    long h = arch_hartid();
    bkl_lock();
    load(h);
    cpus[h].online = 1;
    arch_irq_spread();                 /* its share of the device interrupts (kernel.irq.*) */
    for (char *s = "smp: hart online\n"; *s; s++) klog_putc(*s);
    arch_timer_start(TICK_MS);
    scheduler();
}
