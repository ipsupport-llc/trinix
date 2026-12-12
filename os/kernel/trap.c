/* trap.c - exception dispatch and the system call table (docs/OS.md). */
#include "kernel.h"

int stack_fault(struct proc *p, long va);

/* a user page fault holds no kernel scratch: the stack may grow unlocked,
 * a mapping's page be zeroed unlocked */
static int stack_fault_unlocked(struct proc *p, long va)
{
    int r;
    UNLOCK_OK(r = stack_fault(p, va));
    return r;
}

static int mm_fault_unlocked(struct proc *p, long va, int write)
{
    int r;
    UNLOCK_OK(r = mm_fault(p, va, write));
    return r;
}

static char *cause_name(long c)
{
    switch (c) {
    case EXC_PFLT_R: return "segmentation fault (read)";
    case EXC_PFLT_W: return "segmentation fault (write)";
    case EXC_ILLEGAL: return "illegal instruction";
    case EXC_DIV0: return "division by zero";
    case EXC_PRIV: return "privileged operation";
    case EXC_ALIGN: return "misaligned access";
    }
    return "unknown exception";
}

static void fault(long cause, long val)
{
    if ((cause == EXC_PFLT_R || cause == EXC_PFLT_W) && val >= 0 && val < USTACK_TOP) {
        int prot;
        long fr = pmap_lookup(cur->tg->pt, val / PAGE, &prot);
        int ok = prot == PROT_RW || (prot == PROT_R && cause == EXC_PFLT_R);
        if (ok && fr >= first_frame && fr < nframes && cur->tg->nthreads > 1) {
            arch_pt_load(cur->tg->pt);              /* another thread mapped it meanwhile */
            return;
        }
        if (ok)        /* one thread: the hart saw no such entry. A clue for the 4-hart crash */
            kprintf("%s[%d]: fault on a mapped page: va %ld frame %ld prot %d table %ld PTBR %ld hart %d\n", cur->name,
                    cur->pid, val, fr, prot, cur->tg->pt, arch_pt_current(), this_cpu);
    }
    if (cur->tkill) { thread_leave(); return; }   /* its process is ending anyway */
    if (cause == EXC_PFLT_W && cow_fault(cur, val) == 0) return;   /* a page fork shared */
    if ((cause == EXC_PFLT_R || cause == EXC_PFLT_W) &&
        (mm_fault_unlocked(cur, val, cause == EXC_PFLT_W) == 0 || stack_fault_unlocked(cur, val) == 0)) {
        arch_pt_load(cur->tg->pt);        /* new PTEs: flush the TLB */
        return;
    }
    long sig = cause == EXC_DIV0 ? SIGFPE : cause == EXC_ILLEGAL ? SIGILL : SIGSEGV;
    /* a handler takes it, with the address (the pc for SIGILL and
     * SIGFPE); it returns to the instruction, which faults again unless
     * the handler changed something or left by siglongjmp */
    int code = sig == SIGFPE ? FPE_INTDIV : sig == SIGILL ? ILL_ILLOPC : cause == EXC_PRIV ? SEGV_ACCERR :
               (cause == EXC_PFLT_R || cause == EXC_PFLT_W) && val >= 0 && val < USTACK_TOP &&
               (mm_in(cur->tg, val) || pmap_lookup(cur->tg->pt, val / PAGE, 0)) ? SEGV_ACCERR : SEGV_MAPERR;
    if (sig_fault((int)sig, code, sig == SIGSEGV ? val : arch_user_pc(cur->tf))) return;
    char *core = core_dump(sig, cause, val);
    kprintf("%s[%d]: %s at %ld (pc %ld)%s%s\n", cur->name, cur->pid,
            cause_name(cause), val, arch_user_pc(cur->tf), core ? ", core dumped to " : "", core ? core : "");
    do_exit(core ? -(sig + 128) : -sig);           /* +128: core dumped */
}

/* does system call num need the file system lock? Calls that only move
 * data through a pipe, a socket or a terminal, poll, and the clock do
 * not: they keep the console and the network going while a disk
 * request sleeps */
static int fs_call(long num)
{
    if (!fs_serial) return 0;
    if (num == 9 || num == 19 || num == 39) return 0;    /* getpid, clock, poll */
    if (num == 64) {
        long call = arch_sysarg(cur->tf, 1);
        if (call == 11 || call == 12) return 0;  /* sendto, recvfrom */
    }
    if (num != 3 && num != 4) return 1;                 /* read or write */
    struct file *f = fd_get(cur->tg, arch_sysarg(cur->tf, 1));
    if (!f || f->type == FD_PIPE || f->type == FD_SOCKET) return 0;
    return !(file_tty(f) || (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_PTM));
}

void trap(void)
{
    long cause = arch_trap_cause(), val = arch_trap_value();   /* this hart's registers */
    smp_enter();                       /* the big lock; cur = this hart's process */
    blocked = 0;
    if (cause == EXC_IRQ) {
        irq_from_user = arch_irq_from_user();
        handle_irqs();
    } else if (cause == EXC_SYSCALL) {
        kst.syscalls++;
        /* stopped while it ran on this hart (its parent may already have
         * been told): the call starts when the process continues. Also
         * when the thread must leave too (SIGKILL, exit): the loop below
         * ends it, and the call never runs */
        if (cur->tg->stopped) arch_restart(cur->tf);
        else {
            long num = arch_sysno(val);
            int fs = fs_call(num);
            if (fs) fs_enter();
            cpus[this_cpu].doing = num + 1;
            syscall(num);
            cpus[this_cpu].doing = 0;
            if (fs) fs_leave();
        }
    }
    else {
        kst.faults++;
        fs_enter();                    /* a fault may read a mapped file */
        cpus[this_cpu].doing = -2000 - cause;
        fault(cause, val);
        cpus[this_cpu].doing = 0;
        fs_leave();
    }
#if defined(__riscv) && !defined(__trinix_archcheck__)
    rv_sd_check();
#endif
    trap_tail();
}

/* the way back to user mode: another thread first if this one sleeps or
 * its turn is over, then signals, an exit, a stop; a new thread starts
 * here too (proc.c thread_start) */
void trap_tail(void)
{
    for (;;) {
        cpus[this_cpu].doing = -6000;
        if (need_resched || cur->state != P_RUNNING || proc_parked(cur)) schedule();
        if (cur->tkill) { thread_leave(); continue; }       /* exit or exec in another thread */
        if (cur->killed) { do_exit(-cur->killed); continue; }
        if (sig_pending(cur)) {        /* a handler's frame, or a core dump: the file system's */
            fs_enter();
            int taken = deliver_signals();
            fs_leave();
            if (taken) continue;
        }
        if (proc_parked(cur)) continue;          /* stopped (job control) */
        cur->sigcut = 0;                         /* back to user mode: msleep's call is over */
        cpus[this_cpu].doing = 0;
        return;
    }
}

static long sys_sbrk(long n)
{
    long old = cur->tg->brk, nb = old + n;
    long top = cur->tg->mmap_lo ? cur->tg->mmap_lo : cur->tg->stack_lo;   /* the mappings, else the stack */
    if (nb < cur->tg->heap_lo || nb > top - PAGE) return -ENOMEM;
    int r = 0;
    if (n > 0) UNLOCK_OK(r = uvm_map_zero(cur, old, nb));
    if (r < 0) {
        uvm_unmap(cur, old, nb);
        return -ENOMEM;
    }
    if (n < 0) uvm_unmap(cur, nb, old);
    cur->tg->brk = nb;
    arch_pt_load(cur->tg->pt);
    return old;
}

struct procinfo { long pid, ppid, state, pages, cputicks; char name[16]; };

static long sys_procinfo(long slot, long va)
{
    struct procinfo pi;
    if (slot < 0 || slot >= nprocs) return -EINVAL;   /* past the slots made: the end */
    struct proc *p = &PROC_AT(slot);
    kmemset((char *)&pi, 0, sizeof pi);
    if (!jail_sees(p)) {                  /* another jail's, or the host's: an empty slot */
        if (copyout(cur, va, (char *)&pi, sizeof pi) < 0) return -EFAULT;
        return 0;
    }
    pi.state = p->tg && p->tg->stopped && p->state != P_ZOMBIE ? P_STOPPED :
               p->state == P_DISKWAIT ? P_SLEEPING : p->state;
    if (p->state != P_UNUSED) {
        pi.pid = p->pid;
        pi.ppid = p->ppid;
        pi.cputicks = p->cputicks;
        pi.pages = uvm_pages(p);
        safestrcpy(pi.name, p->name, 16);
    }
    if (copyout(cur, va, (char *)&pi, sizeof pi) < 0) return -EFAULT;
    return 0;
}

/* the calls that are cancellation points (POSIX): the blocking ones,
 * read and write, waits, sleeps, poll, the socket calls that wait, a
 * futex wait libc marks (cond_wait, join, sem_wait), fsync, open */
static int cancel_point(long num, long a1, long a2)
{
    switch (num) {
    case 3: case 4: case 5: case 7: case 11: case 38: case 39: case 55: case 82: case 85: case 94:
        return 1;
    case 64:                           /* socketcall: connect, accept, send, recv, sendto, recvfrom, sendmsg, recvmsg, accept4 */
        return a1 == 3 || a1 == 5 || (a1 >= 9 && a1 <= 12) || a1 == 16 || a1 == 17 || a1 == 18;
    case 73: return (a2 & 128) != 0;   /* FUTEX_CANCEL */
    }
    return 0;
}

void syscall(long num)
{
    long *tf = cur->tf;
    long a1 = arch_sysarg(tf, 1), a2 = arch_sysarg(tf, 2), a3 = arch_sysarg(tf, 3), r;
    char path[MAXPATH];
    restarted = cur->restart;          /* this TRAP ran before and slept */
    cur->restart = 0;
    cur->sysnum = num;                 /* for a signal that comes while it sleeps (signal.c) */
    if (!restarted) { cur->timedout = 0; cur->wake = 0; }
    if ((cur->cancel & 3) == 1 && ((cur->cancel & 4) || cancel_point(num, a1, a2)) && num != 107) {   /* cancelled, and it lets it happen */
        arch_sysret(tf, -ECANCELED);
        return;
    }
    switch (num) {
    case 1: do_exit((int)a1); return;
    case 72: thread_leave(); return;
    case 71: case 73: case 74: case 75: case 106: case 107: r = sys_thread(num, a1, a2, a3); break;   /* thread.c */
    case 2: r = do_fork(); break;
    case 7: r = do_wait(a1, 0); break;
    case 55: r = do_wait(a1, (int)(a2 % 2)); break;
    case 85: r = do_waitpid((int)a1, a2, (int)a3); break;   /* waitpid(pid, &st, options) */
    case 57: {                                        /* atbase(fd): next lookup starts there */
        struct file *f = fd_get(cur->tg, a1);
        if (cur->atbase) { iput(cur->atbase); cur->atbase = 0; }
        if (a1 == -100) { r = 0; break; }             /* AT_FDCWD */
        if (!f || f->type != FD_INODE || f->ip->type != T_DIR) { r = f ? -ENOTDIR : -EBADF; break; }
        cur->atbase = idup(f->ip);
        r = 0;
        break;
    }
    case 58: {                                        /* klog(op, buf, n) */
        if (jailed()) { r = -EPERM; break; }          /* the kernel's log is the host's */
        if (a1 == 1) { r = cur->uid ? -EPERM : (klog_clear(), 0); break; }   /* clear */
        if (a1 == 2) {                                /* append a line (syslog; root) */
            char m[243];
            if (cur->uid) { r = -EPERM; break; }
            long n = a3 < 0 ? 0 : a3 > 242 ? 242 : a3;
            if (copyin(cur, m, a2, n) < 0) { r = -EFAULT; break; }
            klog_user(m, n);
            r = 0;
            break;
        }
        r = -EINVAL;
        break;
    }
    case 60: r = sys_mount(a1, a2, a3); break;      /* mount(path, flags, device) */
    case 61: r = sys_modalloc(a1); break;           /* module.c */
    case 62: r = sys_modload(a1); break;
    case 63: r = sys_modunload(a1); break;
    case 64: r = sys_socketcall(a1, a2); break;     /* net.c */
    case 90: case 91: case 92: r = sys_mmap(num, a1, a2, a3); break;             /* mmap.c */
    case 93: case 94: case 95: case 96: r = sys_sigctl(num, a1, a2, a3); break;  /* sigctl.c */
    case 59: {                                        /* statfs(path, buf[5]) */
        char path[MAXPATH];
        long st[5];
        if (copyinstr(cur, path, a1, MAXPATH) < 0) { r = -EFAULT; break; }
        struct inode *ip = namei(path);
        if (!ip) { r = -namei_err; break; }
        int dev = ip->dev;
        iput(ip);
        st[0] = BSIZE;                                /* block size, trytes */
        st[1] = mounts[dev].sb.nblocks - mounts[dev].sb.datastart;   /* data blocks */
        st[2] = fs_free_blocks(dev);
        st[3] = mounts[dev].sb.ninodes - 1;
        st[4] = fs_free_inodes(dev);
        r = copyout(cur, a2, (char *)st, sizeof st) < 0 ? -EFAULT : 0;
        break;
    }
    case 56: {                                        /* getpgid(pid) */
        r = -ESRCH;
        for (int i = 0; i < nprocs; i++)
            if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).pid == (a1 ? a1 : cur->pid) && jail_sees(&PROC_AT(i))) r = PROC_AT(i).pgid;
        break;
    }
    case 8:
        if (copyinstr(cur, path, a1, MAXPATH) < 0) { r = -EFAULT; break; }
        if (cur->tg->nthreads > 1 && !restarted) {   /* a missing file kills no thread */
            struct inode *ip = namei(path);
            if (!ip) { r = -namei_err; break; }
            iput(ip);
        }
        if (!threads_alone()) return;  /* asleep until the other threads have left */
        r = do_exec(path, a2, a3);
        if (r == 0) return;            /* registers already set up */
        break;
    case 9: r = cur->pid; break;
    case 10: r = sys_sbrk(a1); break;
    case 11:
        if (a1 > 0 && !cur->killed && !sig_pending(cur)) {
            cur->wake = clock_ms() + a1;
            sleep_on(-2);
            arch_unrestart(tf);        /* sleeping is the whole call */
            cur->restart = 0;
            arch_sysret(tf, 0);
            return;
        }
        r = a1 > 0 && sig_pending(cur) ? a1 : 0;   /* a handler is to run first: all of it left */
        break;
    case 18: r = do_kill((int)a1, (int)a2); break;
    case 105: r = do_tkill((int)a1, (int)a2); break;   /* pthread_kill */
    case 35: r = sys_sigaction(a1, a2, a3); break;
    case 97: r = sys_sigaction2(a1, a2, a3); break;
    case 98: case 99: case 100: case 101: r = sys_jail(num, a1, a2, a3); break;   /* jail.c */
    case 36: sys_sigreturn(); return;
    case 37: {
        long now = clock_ms();
        r = cur->alarm_at ? (cur->alarm_at - now + 999) / 1000 : 0;
        cur->alarm_at = a1 > 0 ? alarm_due(now, a1 > 1000000000L ? 1000000000000L : a1 * 1000) : 0;   /* no overflow */
        cur->alarm_itv = 0;                           /* alarm() is ITIMER_REAL with no interval */
        break;
    }
    case 38:                           /* pause: wait for a handler (sigctl.c) */
        sig_suspend(sig_maskword(cur));
        return;
    case 19: r = clock_ms(); break;
    case 34: r = epoch(); break;
    case 103: r = sys_realtime(0, a1, 0); break;
    case 104: r = sys_realtime(1, a1, a2); break;
    case 39: r = sys_poll(a1, a2, a3); break;
    case 40: r = cur->ruid; break;
    case 41: r = cur->uid; break;
    case 42: r = cur->rgid; break;
    case 43: r = cur->gid; break;
    case 44:                                          /* setuid */
        if (cur->uid == 0) { cur->uid = cur->ruid = cur->suid = (int)a1; r = 0; }
        else if (a1 == cur->ruid || a1 == cur->suid) { cur->uid = (int)a1; r = 0; }
        else r = -EPERM;
        break;
    case 45:                                          /* setgid */
        if (cur->uid == 0) { cur->gid = cur->rgid = cur->sgid = (int)a1; r = 0; }
        else if (a1 == cur->rgid || a1 == cur->sgid) { cur->gid = (int)a1; r = 0; }
        else r = -EPERM;
        break;
    case 65: case 66: case 67: case 68: case 69: case 70: case 76:
        r = sys_proc2(num, a1, a2, a3);               /* sysproc.c */
        break;
    case 48: r = cur->umask; cur->umask = (int)(a1 % 512); break;
    case 20:
        if (cur->uid != 0 || jailed()) { r = -EPERM; break; }
        /* fs_setstate flushes the completed writes before the clean flag. */
        fs_unmount_all();                             /* every file system clean, the root last */
        rtc_sync();                                   /* the machine's clock keeps this run's time */
        kprintf(a1 == 254 ? "trinix: reboot\n" : "trinix: shutdown\n");
        arch_halt(a1);
        r = 0;
        break;
    case 23: r = sys_procinfo(a1, a2); break;
    case 24: {
        struct proc *p = cur;
        if (a1 && a1 != cur->pid) {
            p = 0;
            for (int i = 0; i < nprocs; i++)
                if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).pid == a1 && PROC_AT(i).tid == a1 && PROC_AT(i).ppid == cur->pid)
                    p = &PROC_AT(i);
            if (!p) { r = -ESRCH; break; }
        }
        long pg = a2 ? a2 : p->pid;
        if (pg < 0) { r = -EINVAL; break; }
        /* POSIX: in the caller's session, not a session leader, and the
         * group is the process's own or one that exists in the session
         * (another member, a zombie too); no joining a group elsewhere,
         * whose members a terminal could then signal */
        if (p->sid != cur->sid || (p->pid == p->sid && pg != p->pgid)) { r = -EPERM; break; }
        if (pg != p->pid && pg != p->pgid) {
            int found = 0;
            for (int i = 0; i < nprocs && !found; i++) {
                struct proc *q = &PROC_AT(i);
                if (q != p && q->state != P_UNUSED && q->tid == q->pid && q->pid != p->pid &&
                    q->pgid == pg && q->sid == cur->sid && jail_sees(q)) found = 1;
            }
            if (!found) { r = -EPERM; break; }
        }
        p->pgid = (int)pg;
        group_sync(p);
        r = 0;
        break;
    }
    case 25: r = sys_tcsetpgrp(a1, a2); break;       /* tcsetpgrp(pgid, fd) */
    case 27: r = cur->ppid; break;
    default:
        r = sys_file(num, a1, a2, a3);
        break;
    }
    if (!blocked) arch_sysret(tf, r);
    if (cur->tg && cur->tg->nthreads > 1) group_sync(cur);   /* ids, groups, umask: per process */
}
