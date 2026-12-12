/* proc.c - process table, scheduler, fork/exit/wait/kill, sleep/wakeup.
 *
 * The big lock serializes the process table. Blocking uses restart
 * semantics (docs/OS.md): sleep_on() rewinds the user pc to the TRAP so
 * the call runs again after wakeup().
 */
#include "kernel.h"
#include "vport.h"

struct proc *proc_chunk[NPROC_MAX / PCHUNK];
int nprocs;
static struct tgroup *tg_chunk[NPROC_MAX / PCHUNK];
static int ntgroups;
#define TG_AT(i) (tg_chunk[(i) / PCHUNK][(i) % PCHUNK])
struct proc *cur;
long curtf;
long ticks;
struct kstats kst;
int irq_from_user;                     /* the interrupted context was U mode */
int need_resched, blocked, restarted;
static int nextpid = 1;
#define PAGES_OF(n) (((n) + PAGE - 1) / PAGE)

/* Kernel stacks (docs/OS.md "Kernel stacks"): each slot has one, taken
 * from frames when the slot is first used and kept for its next
 * threads, and a saved context; each hart's scheduler loop runs on the
 * hart's own stack with a context of its own. A thread in the kernel
 * gives the hart up with schedule(), which switches to the scheduler;
 * the scheduler switches to the next thread, which goes on where it
 * gave the hart up (or, new, in thread_start). A thread that ended is
 * switched away from before any other hart can take the kernel lock and
 * reuse its slot, so its stack is never in use twice. */
static long sched_ctx[NCPU][KCTX_WORDS];
#define KSTACK_TOP(p) ((long)(p)->kstack + KSTACK_PAGES * PAGE)

/* The table grows: slots come in chunks of PCHUNK from frames (not the
 * kernel image, whose size the boot area limits), made when no slot is
 * free, up to NPROC_MAX; a chunk never moves, so a struct proc * stays
 * good. The groups' table grows the same way. */
static int proc_grow(void)
{
    if (nprocs >= NPROC_MAX) return 0;
    struct proc *c = (struct proc *)frames_alloc((int)PAGES_OF(PCHUNK * sizeof(struct proc)));
    if (!c) return 0;
    kmemset((char *)c, 0, PCHUNK * sizeof(struct proc));
    for (int k = 0; k < PCHUNK; k++) {
        c[k].state = P_UNUSED;
        c[k].slot1 = nprocs + k + 1;
    }
    proc_chunk[nprocs / PCHUNK] = c;   /* the kernel lock is held: every walker sees both */
    nprocs += PCHUNK;
    return 1;
}

static int tg_grow(void)
{
    if (ntgroups >= NPROC_MAX) return 0;
    struct tgroup *c = (struct tgroup *)frames_alloc((int)PAGES_OF(PCHUNK * sizeof(struct tgroup)));
    if (!c) return 0;
    kmemset((char *)c, 0, PCHUNK * sizeof(struct tgroup));
    tg_chunk[ntgroups / PCHUNK] = c;
    ntgroups += PCHUNK;
    return 1;
}

void proc_init(void)
{
    if (!proc_grow() || !tg_grow()) panic("no memory for the process table");
    cur = idle_proc();
    curtf = (long)cur->tf;
}


/* a free slot, not runnable yet; its tid is also a fresh pid */
struct proc *proc_alloc(void)
{
    static int hint;                   /* the last slot taken: the search starts after it */
    int n = nprocs, i = -1;
    for (int k = 1; k <= n && i < 0; k++)
        if (PROC_AT((hint + k) % n).state == P_UNUSED) i = (hint + k) % n;
    if (i < 0) {                       /* all in use: a new chunk */
        if (!proc_grow()) return 0;
        i = n;
    }
    hint = i;
    struct proc *p = &PROC_AT(i);
    if (!p->kstack && !(p->kstack = frames_alloc(KSTACK_PAGES))) return 0;
    char *ks = p->kstack;
    kmemset((char *)p, 0, sizeof(struct proc));
    p->slot1 = i + 1;
    p->kstack = ks;
    arch_kctx_init(p->kctx, KSTACK_TOP(p), thread_start);
    p->pid = p->tid = nextpid++;
    p->state = P_SLEEPING;            /* not runnable until set up */
    p->chan = -1;
    return p;
}

struct tgroup *tg_alloc(void)
{
    for (int i = 0; i < ntgroups || tg_grow(); i++) {
        struct tgroup *g = &TG_AT(i);
        if (g->used) continue;
        kmemset((char *)g, 0, sizeof(struct tgroup));
        g->used = 1;
        g->nthreads = 1;
        fd_init(g);
        return g;
    }
    return 0;
}

/* a new process: a slot with a group and an empty page table */
static struct proc *proc_new(void)
{
    struct proc *p = proc_alloc();
    if (!p) return 0;
    p->startticks = clock_ms();
    struct tgroup *g = tg_alloc();
    if (g) g->pt = pmap_create();
    if (!g || !g->pt) {
        if (g) g->used = 0;
        p->state = P_UNUSED;
        p->pid = 0;
        return 0;
    }
    p->tg = g;
    return p;
}

void sleep_on(long chan)
{
    BKL_HELD("sleep_on");
    if (net_held()) panic("sleep under network lock");
    /* a signal (or SIGKILL) may have come while the process ran on
     * another hart: then it must not sleep, but take the signal; the
     * call is restarted afterwards as usual */
    if (!cur->killed && !cur->tkill && !sig_pending(cur)) cur->state = P_SLEEPING;
    cur->chan = chan;
    arch_restart(cur->tf);             /* re-execute the TRAP */
    cur->restart = 1;
    blocked = 1;
}

/* a thread asleep in poll(): does a wakeup on chan concern its files? */
static int polls(struct proc *p, long chan)
{
    if (p->npchan < 0) return 1;
    for (int k = 0; k < p->npchan; k++) if (p->pchan[k] == chan) return 1;
    return 0;
}

/* wakeups counted by channel (a hash of it): kqueue's EV_CLEAR tells
 * new activity on a file from a file that stayed ready (kqueue.c) */
unsigned long wseq[WSEQ_N];

void wakeup(long chan)
{
    BKL_HELD("wakeup");
    int woke = 0;
    wseq[WSEQ_SLOT(chan)]++;
    if (kq_watches) kq_wake(chan);
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state == P_SLEEPING && (PROC_AT(i).chan == chan || (PROC_AT(i).chan == POLL_CHAN && polls(&PROC_AT(i), chan)))) {
            PROC_AT(i).state = P_RUNNABLE;
            PROC_AT(i).woke_ms = clock_ms();
            woke = 1;
        }
    if (woke) smp_wake_idle();
}

long proc_lastpid(void) { return nextpid - 1; }

/* every hart's timer: account the tick; hart 0 also keeps time for
 * everyone (load average, alarms, timeouts) */
void timer_tick(void)
{
    long now = clock_ms();
    struct cpu *c = &cpus[this_cpu];
    long tk = arch_instret(), uk = arch_uinstret(), dk = tk - c->last_tk, du = uk - c->last_uk;
    c->tick_ms = now;
    c->last_tk = tk;                   /* this hart's own counters: the split is per hart */
    c->last_uk = uk;
    if (IN_TABLE(cur) && cur->state == P_RUNNING) {
        cur->cputicks++;
        if (irq_from_user) { kst.user++; c->user++; } else { kst.sys++; c->sys++; }
        /* the kernel runs with IRQs off, so ticks seldom land in it: the
         * tick's user part is the share of user-mode instructions since
         * this hart's last tick (where the machine counts them apart;
         * else where it landed) */
        long m = du > 0 && dk > 0 ? (du >= dk ? 1000 : du * 1000 / dk) : irq_from_user ? 1000 : 0;
        c->busy++;
        c->user_m += m;
    } else { kst.idle++; c->idle_ticks++; }
    long interval = now - c->mips_sample_ms;
    if (interval >= 1000) {
        long busy_ms = interval - (c->idle_ms - c->mips_sample_idle);
        long retired_k = tk - c->mips_sample_k;
        /* Thousands of instructions per millisecond are millions per second. */
        if (c->mips_sample_ms && busy_ms > 100 && retired_k > 0) {
            c->mips_x100 = retired_k * 100 / busy_ms;
            kst.mips_x100 = c->mips_x100;
        }
        c->mips_sample_ms = now;
        c->mips_sample_idle = c->idle_ms;
        c->mips_sample_k = tk;
    }
    need_resched = 1;
    if (this_cpu != 0) return;
    ticks++;
    net_tick();
#ifdef __x86_64__
    vport_tick();
#endif
    if (ticks % 500 == 0) {            /* load average, every 5 s as Linux does */
        static long e[3] = { 920, 983, 994 };   /* exp(-5/60), exp(-5/300), exp(-5/900) */
        long n = 0;
        for (int i = 0; i < nprocs; i++)
            if ((PROC_AT(i).state == P_RUNNABLE || PROC_AT(i).state == P_RUNNING) && !proc_parked(&PROC_AT(i))) n++;
        for (int i = 0; i < 3; i++) kst.load[i] = (kst.load[i] * e[i] + n * (1000 - e[i]) * 1000) / 1000;
    }
#if defined(__riscv) && !defined(__trinix_archcheck__)
    arch_heartbeat_tick(now, kst.load[0]);
#endif
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).alarm_at && now >= PROC_AT(i).alarm_at) {
            struct proc *p = &PROC_AT(i);
            int live = p->state != P_UNUSED && p->state != P_ZOMBIE;
            /* ITIMER_REAL's interval reloads it (sigctl.c); a late tick skips the missed ones */
            p->alarm_at = live && p->alarm_itv ? p->alarm_at + p->alarm_itv : 0;
            if (p->alarm_at && p->alarm_at <= now) p->alarm_at = now + p->alarm_itv;
            send_sig(p, SIGALRM);
        }
    if (ticks % 20 == 3)             /* the console may have been resized */
        tty_cons_resize();
    if (ticks % 50 == 1) {           /* hints for the machine monitor */
        int n = 0;
        for (int i = 0; i < nprocs; i++) if (PROC_AT(i).state != P_UNUSED) n++;
        arch_mon_hint(n, frames_free());
    }
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state == P_SLEEPING && p->wake && now >= p->wake) {
            p->wake = 0;
            p->timedout = 1;
            p->state = P_RUNNABLE;
        }
    }
    need_resched = 1;
}

static int power_pending, reboot_pending;

/* a request for init (pid 1): its signal once init has a handler for it,
 * so a request during boot waits instead of killing init */
static int signal_init(int sig)
{
    struct proc *init = find_pid(1);
    if (!init || !init->tg) return 0;
    long handler = init->tg->sighand[sig];
    if (handler == SIG_DFL_K || handler == SIG_IGN_K) return 0;
    send_sig(init, sig);
    return 1;
}

static void power_to_init(void)
{
    if (signal_init(SIGUSR1)) power_pending = 0;
}

/* the power button's request, from the kernel (thermal.c's critical
 * temperature): init's orderly power-off */
void poweroff_request(void)
{
    power_pending = 1;
}

/* Ctrl-Alt-Del on a keyboard (kernel.ctrlaltdel): init's runlevel 6, the
 * orderly reboot `reboot` asks for */
void ctrlaltdel_request(void)
{
    reboot_pending = 1;
}

/* drain pending IRQs by polling (used while idle; IRQs are off in S) */
void handle_irqs(void)
{
    for (;;) {
        long n = arch_irq_pending();
        if (!n) break;
        arch_irq_ack(n);
        cpus[this_cpu].doing = -n;
        cpus[this_cpu].nirq++;
        if (n == IRQ_TIMER) { kst.irq_timer++; timer_tick(); }
        else if (n == IRQ_CON) { kst.irq_con++; tty_intr(); }
        else if (n == IRQ_POWER) power_pending = 1;
        else if (n != IRQ_IPI) irq_dispatch((int)n);   /* a module's device */
        /* IRQ_IPI: only wakes the hart; it looks for work in schedule() */
        cpus[this_cpu].doing = 0;
    }
    if (power_pending) power_to_init();   /* keep early requests until init can take them */
    if (reboot_pending && signal_init(SIGUSR2)) reboot_pending = 0;
}

static void switch_to(struct proc *p)
{
    cpus[this_cpu].picked = p;
    if (p != cur) kst.ctxt++;
    if (p->woke_ms) {                      /* from wakeup() to running, in ms: /proc/stat's wakelat */
        long d = clock_ms() - p->woke_ms;
        kst.wakelat[d < 1 ? 0 : d < 2 ? 1 : d < 5 ? 2 : d < 10 ? 3 : d < 20 ? 4 : 5]++;
        p->woke_ms = 0;
    }
    cur = p;
    p->state = P_RUNNING;
    curtf = (long)p->tf;
    /* A thread with no table any more is ending its process (or in an
     * exec between the old image and the new): thread_leave freed the
     * table, then slept - mm_free writing a file mapping back (iperf3's
     * buffer is a mapped file in /tmp) waits for the SD. It runs on the
     * kernel's table until it is done. Loading the freed one stopped the
     * hart dead: the frame was soon someone's TCP buffer. */
    if (p->tg->pt) arch_pt_switch(p->tg->pt);   /* also flushes the TLB */
    else arch_pt_idle();
}

static int can_run(struct proc *p)
{
    return (p->state == P_RUNNABLE || (p == cur && p->state == P_RUNNING)) && !proc_parked(p);
}

/* nice values (sysproc.c's setpriority, docs/OS.md "Priorities"): a
 * thread whose process's nice value is d above the lowest among those
 * that can run waits d / 2 ticks after it was picked before it is
 * picked again, unless nothing else can run. With equal values (and
 * until a value other than 0 is ever set) this is plain round robin. */
static void nice_turn(struct proc *p)
{
    int low = 19;
    if (!nice_any) return;
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).tg && PROC_AT(i).tg->nice < low && can_run(&PROC_AT(i))) low = PROC_AT(i).tg->nice;
    p->runafter = ticks + (p->tg->nice - low) / 2;
}

/* the next thread that can run, round robin after cur (nice values
 * delay one picked recently); 0 when none can */
static struct proc *pick(int start)
{
    struct proc *later = 0;            /* one that can run but waits for its turn (nice) */
    int n = nprocs;
    for (int k = 0; k <= n; k++) {
        struct proc *p = k < n ? &PROC_AT((start + k) % n) : later;
        if (!p) break;
        if (!can_run(p)) continue;
        if (k < n && p->runafter > ticks) { if (!later) later = p; continue; }
        return p;
    }
    return 0;
}

/* a hart's scheduler, on the hart's own stack: run the next thread until
 * it gives the hart up, again and again; idle while there is none */
int scheduler_running;

void scheduler(void)
{
    scheduler_running = 1;
    for (;;) {
        need_resched = 0;
        /* IRQs are polled (the kernel runs with them off): before, every
         * switch passed through a trap and its poll; threads that now
         * hand the hart to each other inside the kernel would leave the
         * console, the disk and the timer waiting */
        int start = IN_TABLE(cur) ? cur->slot1 : 0;
        irq_from_user = 0;
        handle_irqs();
#if defined(__riscv) && !defined(__trinix_archcheck__)
        rv_sd_check();
#endif
        cpus[this_cpu].doing = -3000;
        struct proc *p = pick(start);
        if (p) {
            if (cur->state == P_RUNNING && cur != p) cur->state = P_RUNNABLE;
            switch_to(p);
            arch_kstack_set(this_cpu, KSTACK_TOP(p));   /* its traps land on its own stack */
            nice_turn(p);
            arch_switch(sched_ctx[this_cpu], p->kctx);
            continue;                  /* p gave the hart up (schedule) */
        }
        if (cur->state == P_RUNNING) cur->state = P_RUNNABLE;
        cur = idle_proc();
        curtf = (long)cur->tf;
        smp_idle();                    /* without the lock until an IRQ */
        handle_irqs();
    }
}

/* The running thread gives the hart up: its kernel context and per-call
 * state are kept, and it goes on here when a scheduler picks it again,
 * on whichever hart. A thread that slept to restart its call (sleep_on),
 * or that is runnable and only yields, returns to trap() as before. */
void schedule(void)
{
    if (net_held()) panic("schedule under network lock");
    long doing = cpus[this_cpu].doing;   /* what the thread does: back with it, on whichever hart */
    cpus[this_cpu].doing = -5000;
    struct proc *t = cur;
    if (!IN_TABLE(t)) panic("schedule outside a thread");
    t->k_blocked = blocked;
    t->k_restarted = restarted;
    t->k_irq_from_user = irq_from_user;
    t->k_namei_err = namei_err;
    t->k_unlock_ok = cpus[this_cpu].unlock_ok;
    if (t->state == P_RUNNING) t->state = P_RUNNABLE;
    arch_switch(t->kctx, sched_ctx[this_cpu]);
    blocked = t->k_blocked;            /* this_cpu is the hart it runs on now */
    restarted = t->k_restarted;
    irq_from_user = t->k_irq_from_user;
    namei_err = t->k_namei_err;
    cpus[this_cpu].unlock_ok = t->k_unlock_ok;
    need_resched = 0;
    cpus[this_cpu].doing = doing;
}

/* Sleep on chan until wakeup(chan) and go on right here: no restart of
 * the call. A signal also wakes the thread (as it does a sleep_on): the
 * caller loops on its own condition. */
void ksleep(long chan)
{
    BKL_HELD("ksleep");
    cur->state = P_SLEEPING;
    cur->chan = chan;
    schedule();
}

/* The file system lock. A disk whose requests sleep (the SD on its
 * interrupt) lets other threads into the kernel meanwhile, but a file
 * system operation must not interleave with another. A call that may
 * touch the file system (trap.c fs_call) takes a ticket and waits for
 * its turn; the lock is held for the whole call and handed to the next
 * ticket when it ends, so nobody starves (the gate this replaces let the
 * waiters in only between two requests, and two busy writers kept them
 * out for good). With synchronous disks (fs_serial 0) it costs nothing. */
int fs_serial;
static long fs_next, fs_serving;
static struct proc *fs_holder;
static long fs_since;                  /* when the holder took the lock (the stall check) */

void fs_enter(void)
{
    if (!fs_serial || fs_holder == cur) return;
    long ticket = fs_next++;
    while (ticket != fs_serving || fs_holder) ksleep((long)&fs_serving);   /* a signal: still wait the turn */
    fs_holder = cur;
    fs_since = clock_ms();
}

long fs_lock_chan(void) { return (long)&fs_serving; }   /* what its waiters sleep on */

/* ms the lock has been held while others queue for it (0: nobody waits) */
long fs_lock_wait(long now)
{
    if (!fs_holder) return 0;
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state == P_SLEEPING && PROC_AT(i).chan == (long)&fs_serving) return now - fs_since;
    return 0;
}

void fs_leave(void)
{
    if (fs_holder != cur) return;
    fs_holder = 0;
    fs_serving++;
    wakeup((long)&fs_serving);
}

/* ksleep with a deadline (ms, clock_ms): 1 when it passed (hart 0's tick
 * wakes deadline sleepers) */
int ksleep_until(long chan, long deadline)
{
    cur->wake = deadline;
    cur->timedout = 0;
    ksleep(chan);
    cur->wake = 0;
    return cur->timedout;
}

/* can the caller sleep (a thread, the scheduler running), or must it
 * poll (boot, an idle hart's context)? */
int can_sleep(void)
{
    return IN_TABLE(cur) && scheduler_running;
}

/* A kernel thread: a slot (and an empty user space, for the scheduler's
 * page table switch) whose thread never leaves the kernel; it sleeps and
 * works on its own stack (usb.c's usbd). Signals pass it by. */
static void kthread_entry(void)
{
    blocked = restarted = irq_from_user = 0;
    namei_err = ENOENT;
    cpus[this_cpu].unlock_ok = 0;
    cur->kfn();
    panic("a kernel thread returned");
}

struct proc *kthread_start(void (*fn)(void), char *name)
{
    struct proc *p = proc_new();
    if (!p) return 0;
    p->kfn = fn;
    p->ppid = 0;
    safestrcpy(p->name, name, 16);
    safestrcpy(p->cmdline, name, sizeof p->cmdline);
    arch_kctx_init(p->kctx, KSTACK_TOP(p), kthread_entry);
    p->state = P_RUNNABLE;
    return p;
}

/* a new thread (fork, thread_create, init) enters the kernel here, with
 * the kernel lock, and leaves for user mode as a trap would */
void thread_start(void)
{
    blocked = restarted = irq_from_user = 0;
    namei_err = ENOENT;
    cpus[this_cpu].unlock_ok = 0;
    trap_tail();
    trap_return();
}

/* fork: a new process with a copy of the calling thread (and only it) */
int do_fork(void)
{
    struct proc *np = proc_new();
    if (!np) return -ENOMEM;
    struct tgroup *g = np->tg, *cg = cur->tg;
    g->heap_lo = cg->heap_lo;         /* first: uvm_free walks by them */
    g->brk = cg->brk;
    g->stack_lo = cg->stack_lo;
    int r = (int)fd_room(g, fd_top(cg));   /* the descriptor table: before the copy, which may fail */
    if (r == 0) r = uvm_copy(np, cur);     /* shares the pages (copy-on-write): under the lock, it touches shared counts */
    if (r == 0) UNLOCK_OK(r = mm_fork(np, cur));   /* the mappings: shared or copied (mmap.c) */
    /* stopped meanwhile (the copies let the lock go; its parent may have
     * been told): no child that runs on in a stopped job. The fork is
     * undone and made again when the process continues */
    int again = r == 0 && cg->stopped;
    if (r < 0 || again) {
        uvm_free(np);
        mm_free(g);
        fd_closeall(g);
        g->used = 0;
        np->state = P_UNUSED;
        np->pid = 0;
        if (!again) return -ENOMEM;
        call_again();
        return 0;
    }
    kst.forks++;
    arch_fork_frame(np, cur);          /* the child sees 0 */
    np->ppid = cur->pid;
    safestrcpy(np->exe, cur->exe, MAXPATH);
    np->pgid = cur->pgid;
    np->uid = cur->uid;
    np->gid = cur->gid;
    np->ruid = cur->ruid;
    np->rgid = cur->rgid;
    np->suid = cur->suid;
    np->sgid = cur->sgid;
    np->sid = cur->sid;
    np->ctty = cur->ctty;
    np->nocore = cur->nocore;
    np->umask = cur->umask;
    for (int s = 0; s < NSIG; s++) np->sigmask[s] = cur->sigmask[s];   /* the mask is inherited, timers not */
    for (int s = 0; s < NSIG; s++) {
        g->sighand[s] = cg->sighand[s];
        g->sigamask[s] = cg->sigamask[s];
        g->sigaflags[s] = cg->sigaflags[s];
    }
    g->sigtramp = cg->sigtramp;
    fd_fork(g, cg);
    g->cwd = idup(cg->cwd);
    safestrcpy(g->cwdpath, cg->cwdpath, MAXPATH);
    g->root = idup(cg->root);
    g->nice = cg->nice;
    jail_fork(g, cg);                  /* the child is in its parent's jail */
    np->jid = cur->jid;
    safestrcpy(np->name, cur->name, 16);
    safestrcpy(np->cmdline, cur->cmdline, 128);
    np->state = P_RUNNABLE;
    /* jail_remove came while the copies let the lock go: the child,
     * not yet in its jail then, goes as the others did */
    if (g->jail && g->jail->dying) send_sig(np, SIGKILL);
    return np->pid;
}

/* the process with this pid: its leader (the thread with tid = pid) */
struct proc *find_pid(int pid)
{
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).pid == pid && PROC_AT(i).tid == pid) return &PROC_AT(i);
    return 0;
}

/* ---- job control (docs/OS.md "Job control") ----
 * A process is stopped as a whole: its threads keep their states (a
 * sleeper keeps its channel and deadline) but schedule() passes them
 * over while tg->stopped is set, except a thread that must leave
 * (SIGKILL, exit). waitev keeps one stop or continue for waitpid. */
#define WEV_STOP 1
#define WEV_CONT 2

int proc_parked(struct proc *p) { return p->tg && p->tg->stopped && !p->killed && !p->tkill; }

static void tell_parent(struct proc *p)
{
    struct tgroup *g = p->tg;
    if (g->waitev == WEV_STOP) send_sigchld(p, CLD_STOPPED, g->stopsig);
    else send_sigchld(p, CLD_CONTINUED, SIGCONT);
}

void group_stop(struct proc *p, int sig)
{
    struct tgroup *g = p->tg;
    if (!g || g->stopped || g->exiting || p->pid == 1) return;
    g->stopped = 1;
    g->stopsig = sig;
    g->waitev = WEV_STOP;
    for (int i = 0; i < nprocs; i++)    /* a thread running on another hart traps now */
        if (PROC_AT(i).tg == g && PROC_AT(i).state == P_RUNNING) ipi_thread(&PROC_AT(i));
    tell_parent(p);
}

void group_cont(struct proc *p)
{
    struct tgroup *g = p->tg;
    if (!g || !g->stopped) return;
    g->stopped = 0;
    g->waitev = WEV_CONT;
    tell_parent(p);
}

/* has the group a live member (in session sid; -1: any)? */
int pgrp_live(int pgid, int sid)
{
    for (int i = 0; i < nprocs; i++) {
        struct proc *q = &PROC_AT(i);
        if (q->state == P_UNUSED || (q->state == P_ZOMBIE && !q->tg)) continue;
        if (q->pgid == pgid && (sid < 0 || q->sid == sid)) return 1;
    }
    return 0;
}

/* POSIX: a group is orphaned when no member has a parent in another
 * group of the same session. init counts as outside (on Linux it has a
 * session of its own; here the console's processes share session 0). */
int pgrp_orphaned(int pgid)
{
    for (int i = 0; i < nprocs; i++) {
        struct proc *q = &PROC_AT(i);
        if (q->state == P_UNUSED || !q->tg || q->tid != q->pid || q->pgid != pgid) continue;
        struct proc *pp = find_pid(q->ppid);
        if (pp && pp->tg && pp->pid != 1 && pp->pgid != pgid && pp->sid == q->sid) return 0;
    }
    return 1;
}

/* an exit orphaned a group with a stopped member: SIGHUP, then SIGCONT
 * to every member (POSIX _exit) */
static void orphans_hup(int *pgids, int n)
{
    for (int k = 0; k < n; k++) {
        int pg = pgids[k], stopped = 0, seen = 0;
        for (int j = 0; j < k; j++) if (pgids[j] == pg) seen = 1;
        if (seen || pg <= 1 || !pgrp_orphaned(pg)) continue;
        for (int i = 0; i < nprocs; i++)
            if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).pgid == pg && PROC_AT(i).tg && PROC_AT(i).tg->stopped) stopped = 1;
        if (!stopped) continue;
        tty_signal(pg, SIGHUP);
        tty_signal(pg, SIGCONT);
    }
}

/* the caller's system call runs again when the caller next runs, as
 * after a sleep (a stopped process: when it continues) */
void call_again(void)
{
    arch_restart(cur->tf);
    cur->restart = 1;
    blocked = 1;
}

/* exit() or a fatal signal: the whole process ends with code */
void do_exit(int code)
{
    struct tgroup *g = cur->tg;
    if (cur->pid == 1) {
        kprintf("trinix: init exited (%d)\n", code);
        arch_halt(code);
    }
    if (!g->exiting) {
        g->exiting = 1;
        g->exitcode = code;
    }
    if (g->nthreads > 1) group_kill();
    thread_leave();
}

/* the calling thread ends; the last one ends the process: its files,
 * its memory, and the leader becomes a zombie for wait() */
void thread_leave(void)
{
    struct proc *p = cur, *lead = find_pid(p->pid);
    fs_enter();                        /* closing files, freeing memory: the file system's */
    struct tgroup *g = p->tg;
    if (!lead) lead = p;
    if (p->atbase) { iput(p->atbase); p->atbase = 0; }
    fifo_cancel(p);                    /* an open waiting on a FIFO: its count goes back */
    if (--g->nthreads > 0) {
        if (p->ctid) {                 /* for join: the tid word becomes 0 */
            int z = 0;                 /* the user's tid is an int */
            if (copyout(p, p->ctid, (char *)&z, sizeof z) == 0) futex_wake_va(p->ctid, NPROC_MAX);
        }
        int any = 0;                   /* untaken signals of the process, blocked ones too, go to a thread
                                        * that stays; one sent to this thread (pthread_kill, its SIGPIPE) ends here */
        for (int s = 1; s < NSIG; s++) if (p->sigpend[s] && !p->sigthr[s]) any = 1;
        if (any) {
            struct proc *q = 0;
            p->state = P_ZOMBIE;       /* no target any more */
            for (int i = 0; i < nprocs && !q; i++)
                if (PROC_AT(i).tg == g && PROC_AT(i).state != P_ZOMBIE && PROC_AT(i).state != P_UNUSED) q = &PROC_AT(i);
            for (int s = 1; q && s < NSIG; s++)
                if (p->sigpend[s] && !p->sigthr[s]) {
                    struct ksiginfo *si = &p->siginfo[s];
                    send_sig_info(q, s, si->code, si->pid, si->uid, si->addr, si->status);
                }
        }
        if (p == lead) p->state = P_ZOMBIE;   /* the leader stays until the process ends */
        else { p->state = P_UNUSED; p->pid = 0; p->tg = 0; }
        if (g->nthreads == 1) wakeup((long)&g->nthreads);   /* exec waits for it */
        need_resched = 1;
        fs_leave();
        return;
    }
    tty_exit(p);                       /* a session leader frees its terminal */
    flock_exit(p->pid);                /* its record locks */
    fd_closeall(g);
    if (g->cwd) { iput(g->cwd); g->cwd = 0; }
    if (g->root) { iput(g->root); g->root = 0; }
    uvm_free(p);
    mm_free(g);                        /* after uvm_free, which walks the mappings' pages */
    struct proc *init = find_pid(1);
    static int pgids[256];             /* groups that may be orphaned now (the big lock is held) */
    int npg = 0;
    pgids[npg++] = p->pgid;
    for (int i = 0; i < nprocs; i++) {
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).ppid == p->pid) {
            PROC_AT(i).ppid = 1;
            if (PROC_AT(i).state == P_ZOMBIE && init && init->tg) wakeup((long)init->tg);
            int pg = PROC_AT(i).pgid, seen = 0;  /* each group once */
            for (int j = 0; j < npg && !seen; j++) seen = pgids[j] == pg;
            if (PROC_AT(i).tid == PROC_AT(i).pid && !seen && npg < 256) pgids[npg++] = pg;
        }
    }
    if (p != lead) {
        p->state = P_UNUSED;
        p->pid = 0;
        p->tg = 0;
        p = lead;
    }
    p->exitcode = g->exiting ? g->exitcode : 0;
    p->state = P_ZOMBIE;
    p->tg = 0;                         /* now wait() may take it */
    jail_leave(g);
    g->used = 0;
    int raw = p->exitcode, ks = -raw;  /* exited, killed, or killed with a core (sig + 128) */
    if (raw >= 0) send_sigchld(p, CLD_EXITED, raw % 256);
    else if (ks > 128) send_sigchld(p, CLD_DUMPED, ks - 128);
    else send_sigchld(p, CLD_KILLED, ks);
    orphans_hup(pgids, npg);
    need_resched = 1;
    fs_leave();
}

int do_wait(long status_va, int nohang)
{
    int have = 0;
    for (int i = 0; i < nprocs; i++) {
        struct proc *c = &PROC_AT(i);
        if (c->state == P_UNUSED || c->ppid != cur->pid || c->tid != c->pid) continue;
        have = 1;
        if (c->state == P_ZOMBIE && !c->tg) {
            int pid = c->pid;
            int st = c->exitcode;      /* wait's status is an int */
            if (status_va && copyout(cur, status_va, (char *)&st, sizeof st) < 0) return -EFAULT;
            c->state = P_UNUSED;
            c->pid = 0;
            return pid;
        }
    }
    if (!have) return -ECHILD;
    if (nohang) return 0;
    sleep_on((long)cur->tg);           /* any thread of the parent may wait */
    return 0;
}

/* waitpid(pid, &status, options): pid > 0 that child, -1 any, 0 the
 * caller's group, < -1 group -pid. The status is POSIX's (<sys/wait.h>):
 * code << 8, a signal (+128 with a core), a stop sig << 8 | 127
 * (WUNTRACED), 0xffff for a continue (WCONTINUED). */
#define W_NOHANG 1
#define W_UNTRACED 2
#define W_CONTINUED 8

int do_waitpid(int pid, long status_va, int options)
{
    int have = 0;
    for (int i = 0; i < nprocs; i++) {
        struct proc *c = &PROC_AT(i);
        if (c->state == P_UNUSED || c->ppid != cur->pid || c->tid != c->pid) continue;
        if (pid > 0 ? c->pid != pid : pid == 0 ? c->pgid != cur->pgid : pid < -1 && c->pgid != -pid) continue;
        have = 1;
        int st;                        /* the status is an int */
        struct tgroup *g = c->tg;
        if (c->state == P_ZOMBIE && !g) {
            int raw = c->exitcode, sig = -raw;
            st = raw >= 0 ? raw % 256 * 256 : sig;   /* a core: sig + 128 already */
        } else if (g && g->waitev == WEV_STOP && g->stopped && (options / W_UNTRACED) % 2) st = g->stopsig * 256 + 127;
        else if (g && g->waitev == WEV_CONT && (options / W_CONTINUED) % 2) st = 65535;
        else continue;
        if (status_va && copyout(cur, status_va, (char *)&st, sizeof st) < 0) return -EFAULT;
        int r = c->pid;
        if (g) g->waitev = 0;
        else { c->state = P_UNUSED; c->pid = 0; }
        return r;
    }
    if (!have) return -ECHILD;
    if (options % 2) return 0;         /* WNOHANG */
    sleep_on((long)cur->tg);
    return 0;
}

/* process 1: exec /sbin/init with an empty address space */
void user_init(void)
{
    struct proc *p = proc_new();
    if (!p) panic("no process slot for init");
    p->pgid = 1;
    p->umask = 18;                    /* 022 */
    p->tg->cwd = iget(ROOTINO);
    safestrcpy(p->tg->cwdpath, "/", MAXPATH);
    safestrcpy(p->name, "init", 16);
    cur = p;
    curtf = (long)p->tf;
    int r = do_exec("/sbin/init", 0, 0);
    if (r < 0) {
        kprintf("trinix: cannot exec /sbin/init (%d)\n", r);
        panic_halt(98);               /* as a panic: a board reboots (kernel.panic), the emulator stops */
    }
    p->state = P_RUNNABLE;
    cur = idle_proc();
    curtf = (long)cur->tf;
}
