/* fifo.c - named pipes (docs/OS.md "Named pipes"): mknod, and the open
 * of a FIFO inode, whose files are the ends of one pipe (file.c) shared
 * by everyone who opens the name. The pipe and its data go when the
 * last of its readers and writers is gone.
 *
 * Open waits as POSIX says: O_RDONLY until a writer has the FIFO open,
 * O_WRONLY until a reader has; O_RDWR never waits. With O_NONBLOCK a
 * reader opens at once and a writer with no reader fails with ENXIO.
 *
 * A blocked system call runs again from its start when it wakes
 * ("Blocking = restart"), so the waiting open leaves a record in its
 * thread (struct proc's fifo_*): the inode, its own reference to it,
 * the role, and the other side's count of openers when the wait began.
 * The waiter counts as a reader or writer from the start, so two openers
 * that wait for each other meet, and an opener that came and went while
 * the waiter slept still ends the wait (its count moved, as Linux's
 * r_counter and w_counter). sys_open runs again on the record's inode
 * (no second lookup) and turns the record into its file. The record is
 * undone, its count given back, when the open fails after all (sys_open),
 * when a handler is about to run (the open returns EINTR: signal.c), and
 * when the thread ends (proc.c thread_leave). A stop leaves it alone: a
 * stopped opener stays counted and waits on when it continues.
 */
#include "kernel.h"

/* where waiting openers sleep: every new opener of the pipe wakes them */
#define OPEN_CHAN(p) ((long)&(p)->ropens)

/* count one more reader and/or writer of p */
static void fifo_count(struct pipe *p, int r, int w)
{
    if (r) { p->readopen++; p->ropens++; wakeup((long)&p->nwrite); }
    if (w) { p->writeopen++; p->wopens++; wakeup((long)&p->nread); }
    wakeup(OPEN_CHAN(p));
}

/* f, being opened on the FIFO ip (readable, writable and nonblock set
 * from the flags), becomes an end of its pipe; f keeps the reference
 * to ip. 0 with blocked set: the open waits (and runs again) */
long fifo_attach(struct file *f, struct inode *ip)
{
    struct pipe *p = ip->fifo;
    int err, rd = f->readable && !f->writable, wr = f->writable && !f->readable;
    if (cur->fifo_ip) {                               /* this open again: already counted */
        if (cur->fifo_ip != ip || cur->fifo_rd != rd || !p) return -EIO;   /* sys_open undoes it */
        if (rd ? !p->writeopen && p->wopens == cur->fifo_gen : !p->readopen && p->ropens == cur->fifo_gen) {
            sleep_on(OPEN_CHAN(p));
            return 0;
        }
        iput(cur->fifo_ip);                           /* met: the count becomes f's */
        cur->fifo_ip = 0;
    } else {
        if (wr && f->nonblock && (!p || !p->readopen)) return -ENXIO;
        if (!p) {
            if (!(p = pipe_new(&err))) return err;
            p->ip = ip;
            ip->fifo = p;
        }
        fifo_count(p, f->readable, f->writable);
        if ((rd && !f->nonblock && !p->writeopen) || (wr && !p->readopen)) {
            cur->fifo_ip = idup(ip);                  /* wait, counted */
            cur->fifo_rd = rd;
            cur->fifo_gen = rd ? p->wopens : p->ropens;
            sleep_on(OPEN_CHAN(p));
            return 0;
        }
    }
    f->type = FD_PIPE;
    f->pipe = p;
    f->gen = rd && f->nonblock && !p->writeopen ? p->wopens : -1;   /* poll's hangup waits for a writer (Linux's f_version) */
    return 0;
}

/* p's waiting open, if any, is undone: its count goes back */
void fifo_cancel(struct proc *p)
{
    struct inode *ip = p->fifo_ip;
    if (!ip) return;
    p->fifo_ip = 0;
    if (ip->fifo) pipe_drop(ip->fifo, p->fifo_rd, !p->fifo_rd);
    iput(ip);
}

/* mknod(path, mode, dev): mode's file type (S_IFMT) picks a FIFO
 * (S_IFIFO, anyone) or a device (S_IFCHR, root; dev is major * 256 +
 * minor, <sys/sysmacros.h>); the permissions are mode's, less the umask */
long sys_mknod(long pva, long mode, long dev)
{
    char path[MAXPATH];
    int err = getpath(pva, path);
    struct inode *ip;
    if (err) return err;
    long fmt = mode / 4096 % 16, perm = mode % 4096;
    if (fmt == 1) ip = kcreate_node(path, T_FIFO, perm, &err);               /* S_IFIFO */
    else if (fmt == 2) {                                                      /* S_IFCHR */
        if (cur->uid != 0 || jailed()) return -EPERM;                           /* a jail makes no devices */
        if (dev < 0 || dev % 256 >= 81) return -EINVAL;                       /* rdev: major * 81 + minor */
        ip = kcreate_dev(path, dev / 256, dev % 256, perm, &err);
    } else return -EINVAL;           /* regular files, block devices, directories, sockets, links */
    if (!ip) return err;
    iput(ip);
    return 0;
}
