/* smp.c - several harts (docs/OS.md "SMP").
 *
 * One big kernel lock: a hart takes it when it enters the kernel
 * (smp_enter, from trap) and drops it on the way back to user mode
 * (smp_exit, from trap_return). User code runs on all harts at once;
 * network batches can run under their own locks (netlock.c).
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
/* A test-and-set lock: whichever waiting hart runs takes it. A ticket
 * lock was tried (2026-12-08, rc.44): handing the lock out in order
 * made every hart wait for one whose host thread or vCPU the host had
 * preempted, even with the lock free - smpos timed out under a loaded
 * host in three full runs, never alone. The x86-64 stop on Proxmox it
 * was meant for came from a missing UART read as endless input (mdev.c),
 * not from the lock: with that fixed this lock runs a 4-core KVM VM
 * well. Only CAS touches it. */
static long bkl;
long bkl_owner;                        /* hart + 1 while one holds it (BKL_HELD checks) */
long bkl_since;                        /* when the holder took it (the board's stall check) */
int bkl_pid;                           /* the holder's process then */
static struct proc idle_procs[NCPU];   /* curtf target while a hart idles */

/* TLB shootdown requests, one word per hart: 1 = flush asked */
static long tlb_req[NCPU];

/* A BKL holder breaking a COW page may hold a socket lock too.
 * A hart waiting for either lock must serve its shootdown. */
void tlb_check(void)
{
    long h = arch_hartid();
    if (tlb_req[h]) {
        arch_tlb_flush();
        arch_cas(&tlb_req[h], 1, 0);
    }
}

/* with one hart there is nobody to lock out: no CAS at all. A hart
 * waiting for the lock serves shootdown requests: the holder may be
 * waiting for it (see tlb_shootdown). */
void bkl_lock(void)
{
    if (net_held()) panic("BKL under network lock");
    if (ncpu < 2) return;
    long h = arch_hartid();
    long t0 = 0, told = 0, spins = 0;
    for (;;) {
#if defined(__riscv) && !defined(__trinix_archcheck__)
        if (rv_board) rv_park_check(h);
#endif
        if (arch_cas(&bkl, 0, 1) == 0) break;
        if (!told && ++spins % 4096 == 0) {     /* now and then: a hart that waits 10 s says what for */
            long now = arch_clock_ms();
            if (!t0) t0 = now;
            else if (now - t0 > 10000) {
                told = 1;
                static long reported;
                if (arch_cas(&reported, 0, 1)) continue;      /* one hart reports, the console stays legible */
                long o = bkl_owner - 1, d = o >= 0 && o < NCPU ? cpus[o].doing : 0, n0 = o >= 0 && o < NCPU ? cpus[o].nirq : 0;
                kprintf("bkl: hart %ld waits 10 s for the lock (owner %ld, pid %d, %s %ld, %ld irqs)\n", h, o, bkl_pid,
                        d > 0 ? "in system call" : d < 0 && d > -1000 ? "in irq" : "at mark", d > 0 ? d - 1 : -d, n0);
                long t1 = arch_clock_ms();
                while (arch_clock_ms() - t1 < 1000) ;
                if (o >= 0 && o < NCPU) {
                    struct proc *q = cpus[o].cur;
                    kprintf("bkl: owner %ld took %ld irqs in the next second; it runs pid %d (state %d, last system call %ld), now at %ld\n",
                            o, cpus[o].nirq - n0, q ? q->pid : -1, q ? (int)q->state : -1, q ? q->sysnum : -1, cpus[o].doing);
                    struct proc *k = cpus[o].picked;
                    if (k) kprintf("bkl: its scheduler picked pid %d tid %d '%s' (state %d, tg %lx, table %lx, killed %d tkill %d)\n",
                                   k->pid, k->tid, k->name, (int)k->state, (long)k->tg, k->tg ? k->tg->pt : -1, k->killed, k->tkill);
                }
            }
        }
        tlb_check();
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
 * serves the request without the lock. uvm_unmap keeps references to
 * the removed pages through this point, even against network input. */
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
    bkl_owner = 0;
    arch_cas(&bkl, 1, 0);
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
 * hart and comes back in unlocked_end. Between the two use only
 * private memory or state protected by another lock. */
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

/* Enter with the BKL and a reader slot. A scheduler poll still
 * names the thread that just gave up this hart. Once the BKL goes
 * that thread or its page table can disappear on another hart. */
void net_begin_batch(struct unlocked *u)
{
    BKL_HELD("net_begin_batch");
    if (!net_held()) panic("net_begin_batch");
    if (ncpu > 1 && cur != idle_proc() && cur->state != P_RUNNING) {
        arch_pt_idle();
        cur = idle_proc();
        curtf = (long)cur->tf;
    }
    unlocked_begin(u);
}

void net_end_batch(struct unlocked *u)
{
    net_unlock();
    if (u->on) unlocked_end(u);           /* load drains on BKL entry */
    else net_drain();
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
    net_drain();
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
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state == P_RUNNABLE && !proc_parked(&PROC_AT(i))) { runnable = 1; break; }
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
