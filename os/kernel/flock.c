/* flock.c - POSIX record locks: fcntl F_GETLK, F_SETLK, F_SETLKW
 * (docs/OS.md "Record locks").
 *
 * Locks are advisory and belong to a process (its pid) and a file (its
 * in-core inode): byte ranges [start, end), end LK_INF for "to the end
 * of the file and beyond". A process holds at most one lock on a byte:
 * a new lock replaces what it covers of the process's own, so ranges
 * split and merge. Shared (read) locks of several processes may
 * overlap; an exclusive (write) lock conflicts with any other
 * process's lock on the same bytes. Closing any descriptor of a file
 * releases all the process's locks on it, and so does its exit.
 *
 * F_SETLKW sleeps on LOCK_CHAN and the call restarts when a lock goes
 * away (docs/OS.md "Blocking = restart"): nothing changes before the
 * sleep. A wait that would close a cycle of two processes, each
 * waiting for the other, fails with EDEADLK.
 *
 * The locks are a table that grows in chunks (ktab.c), up to
 * kernel.maxlocks entries (ENOLCK beyond).
 *
 * The same table holds flock()'s locks (docs/OS.md "flock"), BSD's:
 * a whole-file lock, shared or exclusive, that belongs to an open file
 * (struct file, so dup and fork share it, and a second open of the file
 * is another owner), entries with `of` set. They meet only each other,
 * not the record locks. A wait sleeps on LOCK_CHAN as F_SETLKW does;
 * changing a lock's type while it must wait lets the old one go first,
 * as on Linux. The last close of the open file releases it.
 */
#include "kernel.h"

#define F_GETLK  5
#define F_SETLK  6
#define F_SETLKW 7
#define F_RDLCK  0
#define F_WRLCK  1
#define F_UNLCK  2
#define LK_INF   (-1L)                /* end: to the end of the file */
#define LOCK_CHAN (-5)
#define LOCK_SH  1                    /* flock()'s operations (<sys/file.h>) */
#define LOCK_EX  2
#define LOCK_NB  4
#define LOCK_UN  8

/* the user's struct flock (<fcntl.h>): the same fields and types */
struct kflock { short l_type; short l_whence; long l_start; long l_len; long l_pid; };

struct lk {
    int used, type, pid;
    struct inode *ip;
    long start, end;                  /* [start, end); end LK_INF: no end */
    struct file *of;                  /* flock(): the open file that holds it; 0 for a record lock */
};

static struct ktab ltable = { sizeof(struct lk), 1 };
long maxlocks = 4096, nlocks;          /* kernel.maxlocks, kernel.nlocks */

/* a < b for ends, where LK_INF is above everything */
static int before(long a, long b) { return b == LK_INF ? a != LK_INF : a != LK_INF && a < b; }
static int overlap(struct lk *l, long s, long e) { return before(l->start, e) && before(s, l->end); }

static struct lk *lk_new(void)
{
    if (nlocks >= maxlocks) return 0;
    for (long i = 0;; i++) {
        if (i >= ktab_len(&ltable) && ktab_grow(&ltable) < 0) return 0;
        struct lk *l = (struct lk *)ktab_at(&ltable, i);
        if (!l->used) { l->used = 1; l->of = 0; nlocks++; return l; }
    }
}

static void lk_free(struct lk *l) { l->used = 0; nlocks--; }

#define FOR_LOCKS(l) \
    for (long i_ = 0; i_ < ktab_len(&ltable); i_++) \
        if (((l) = (struct lk *)ktab_at(&ltable, i_))->used)

/* another process's lock that a lock of this type and range would meet */
static struct lk *conflict(struct inode *ip, int pid, int type, long s, long e)
{
    struct lk *l;
    FOR_LOCKS(l)
        if (!l->of && l->ip == ip && l->pid != pid && overlap(l, s, e) && (type == F_WRLCK || l->type == F_WRLCK))
            return l;
    return 0;
}

/* is any thread of process pid waiting for a lock that pid2 holds? */
static int waits_for(int pid, int pid2)
{
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state == P_SLEEPING && PROC_AT(i).pid == pid && PROC_AT(i).lkwait == pid2) return 1;
    return 0;
}

/* the free entries a change needs: one for the new lock, one for the
 * right part of a lock it splits; taken before anything changes */
static int reserve(struct lk **a, struct lk **b)
{
    *a = lk_new();
    *b = *a ? lk_new() : 0;
    if (*a && *b) return 0;
    if (*a) lk_free(*a);
    return -ENOLCK;
}

/* the process's locks on ip, with [s, e) set to type (F_UNLCK clears) */
static long apply(struct inode *ip, int pid, int type, long s, long e)
{
    struct lk *na, *nb, *l;
    if (reserve(&na, &nb) < 0) return -ENOLCK;
    FOR_LOCKS(l) {
        if (l == na || l == nb || l->of || l->ip != ip || l->pid != pid || !overlap(l, s, e)) continue;
        if (before(l->start, s) && before(e, l->end)) {     /* [s, e) inside: split in two */
            *nb = *l;
            nb->start = e;
            l->end = s;
            nb = 0;
        } else if (before(l->start, s)) l->end = s;         /* keep the left part */
        else if (before(e, l->end)) l->start = e;           /* keep the right part */
        else lk_free(l);                                    /* covered */
    }
    if (nb) lk_free(nb);
    if (type == F_UNLCK) { lk_free(na); wakeup(LOCK_CHAN); return 0; }
    na->ip = ip;
    na->pid = pid;
    na->type = type;
    na->start = s;
    na->end = e;
    FOR_LOCKS(l) {                                         /* merge touching ranges of the type */
        if (l == na || l->of || l->ip != ip || l->pid != pid || l->type != type) continue;
        if (l->end == na->start) { na->start = l->start; lk_free(l); }
        else if (na->end != LK_INF && l->start == na->end) { na->end = l->end; lk_free(l); }
    }
    wakeup(LOCK_CHAN);                                     /* a write lock made shared */
    return 0;
}

/* fcntl's lock commands; arg is the user's struct flock */
long flock_fcntl(struct file *f, long cmd, long arg)
{
    struct kflock fl;
    if (f->type != FD_INODE || f->ip->type != T_FILE) return -EINVAL;
    if (copyin(cur, (char *)&fl, arg, sizeof fl) < 0) return -EFAULT;
    long base = fl.l_whence == 0 ? 0 : fl.l_whence == 1 ? f->off : fl.l_whence == 2 ? f->ip->size : -1;
    if (base < 0) return -EINVAL;
    long s = base + fl.l_start, e;
    if (fl.l_len > 0) e = s + fl.l_len;
    else if (fl.l_len == 0) e = LK_INF;
    else { e = s; s += fl.l_len; }
    if (s < 0) return -EINVAL;
    int type = fl.l_type;
    if (type != F_RDLCK && type != F_WRLCK && type != F_UNLCK) return -EINVAL;
    struct inode *ip = f->ip;
    if (cmd == F_GETLK) {
        if (type == F_UNLCK) return -EINVAL;
        struct lk *l = conflict(ip, cur->pid, type, s, e);
        if (!l) fl.l_type = F_UNLCK;
        else {
            fl.l_type = (short)l->type;
            fl.l_whence = 0;
            fl.l_start = l->start;
            fl.l_len = l->end == LK_INF ? 0 : l->end - l->start;
            struct proc *h = find_pid(l->pid);
            fl.l_pid = h && !jail_sees(h) ? 0 : l->pid;   /* a holder outside the caller's jail: no pid */
        }
        return copyout(cur, arg, (char *)&fl, sizeof fl) < 0 ? -EFAULT : 0;
    }
    if (type == F_RDLCK && !f->readable) return -EBADF;
    if (type == F_WRLCK && !f->writable) return -EBADF;
    if (type != F_UNLCK) {
        struct lk *l = conflict(ip, cur->pid, type, s, e);
        if (l) {
            if (cmd == F_SETLK) return -EAGAIN;
            if (waits_for(l->pid, cur->pid)) { cur->lkwait = 0; return -EDEADLK; }
            cur->lkwait = l->pid;
            sleep_on(LOCK_CHAN);
            return 0;
        }
    }
    cur->lkwait = 0;
    return apply(ip, cur->pid, type, s, e);
}

/* a descriptor of f closed: the process's locks on its file go */
void flock_close(struct file *f, int pid)
{
    struct lk *l;
    int any = 0;
    if (f->type != FD_INODE) return;
    FOR_LOCKS(l) if (!l->of && l->ip == f->ip && l->pid == pid) { lk_free(l); any = 1; }
    if (any) wakeup(LOCK_CHAN);
}

/* the process ended: all its locks go */
void flock_exit(int pid)
{
    struct lk *l;
    int any = 0;
    FOR_LOCKS(l) if (!l->of && l->pid == pid) { lk_free(l); any = 1; }
    if (any) wakeup(LOCK_CHAN);
}

/* ---- flock() ---- */

static struct lk *flock_of(struct file *f)
{
    struct lk *l;
    FOR_LOCKS(l) if (l->of == f) return l;
    return 0;
}

/* flock(fd, op): LOCK_SH or LOCK_EX, with LOCK_NB not to wait; LOCK_UN */
long flock_file(struct file *f, long op)
{
    struct lk *mine, *l;
    if (f->type != FD_INODE) return -EINVAL;
    int nb = op / LOCK_NB % 2;
    long kind = op - (nb ? LOCK_NB : 0);
    mine = flock_of(f);
    if (kind == LOCK_UN) {
        if (mine) { lk_free(mine); wakeup(LOCK_CHAN); }
        return 0;
    }
    if (kind != LOCK_SH && kind != LOCK_EX) return -EINVAL;
    int type = kind == LOCK_EX ? F_WRLCK : F_RDLCK;
    FOR_LOCKS(l)
        if (l->of && l->of != f && l->ip == f->ip && (type == F_WRLCK || l->type == F_WRLCK)) {
            if (nb) return -EAGAIN;
            if (mine) { lk_free(mine); wakeup(LOCK_CHAN); }
            sleep_on(LOCK_CHAN);
            return 0;
        }
    if (!mine) {
        if (!(mine = lk_new())) return -ENOLCK;
        mine->of = f;
        mine->ip = f->ip;
        mine->pid = cur->pid;
        mine->start = 0;
        mine->end = LK_INF;
    }
    if (mine->type != type) wakeup(LOCK_CHAN);       /* exclusive made shared */
    mine->type = type;
    return 0;
}

/* the last close of an open file: its flock() lock goes */
void flock_release(struct file *f)
{
    struct lk *l = flock_of(f);
    if (l) { lk_free(l); wakeup(LOCK_CHAN); }
}
