/* file.c - open file table, pipes, device dispatch.
 *
 * Open files and pipes live in tables that grow in chunks of frames
 * (ktab.c). kernel.maxfiles caps the open files (ENFILE beyond it;
 * root is exempt, as on Linux, so it can still raise the limit); a
 * pipe's buffer is a frame taken when the pipe is made. A named pipe
 * (fifo.c) is the same pipe, its ends opened by name. */
#include "kernel.h"

/* Four pages fit at least 128 files per chunk on byte machines,
 * enough for MAXFILES_CAP in the 512-entry directory. */
static struct ktab ftable = { sizeof(struct file), 4 };
static struct ktab ptable = { sizeof(struct pipe), 1 };
long maxfiles = 8192;                  /* kernel.maxfiles */
long openfiles;                        /* kernel.openfiles: files with a reference */

struct file *file_alloc(void)
{
    static unsigned long serial;
    if (openfiles >= maxfiles && (cur->uid != 0 || jailed())) return 0;
    for (;;) {
        for (long c = 0; c < ftable.n; c++)
            for (long k = 0; k < ftable.per; k++) {
                struct file *f = (struct file *)ftable.dir[c] + k;
                if (f->ref != 0) continue;
                kmemset((char *)f, 0, sizeof(struct file));
                f->serial = ++serial;
                f->ref = 1;
                openfiles++;
                return f;
            }
        if (ktab_grow(&ftable) < 0) return 0;
    }
}

struct file *file_dup(struct file *f) { f->ref++; return f; }

void file_close(struct file *f)
{
    if (f->ref <= 0) panic("file_close");
    if (--f->ref > 0) return;
    openfiles--;
    if (f->type == FD_PIPE) {
        pipe_drop(f->pipe, f->readable, f->writable);
        if (f->ip) iput(f->ip);
    } else if (f->type == FD_INODE) {
        if (nlocks) flock_release(f);                 /* flock(): the open file's lock */
        if (f->ip->type == T_DEV) dev_close(f);
        iput(f->ip);
    } else if (f->type == FD_SOCKET) {
        sock_close(f);
    } else if (f->type == FD_KQUEUE) {
        kqueue_close(f);
    }
    f->type = FD_NONE;
}

/* a reader (r) and/or a writer (w) of p is gone: a file closed, or a
 * FIFO's waiting open undone (fifo.c). The pipe and its data go with the
 * last of them */
void pipe_drop(struct pipe *p, int r, int w)
{
    if (w) { p->writeopen--; wakeup((long)&p->nread); }
    if (r) { p->readopen--; wakeup((long)&p->nwrite); }
    if (p->readopen || p->writeopen) return;
    frame_unref(V2P(p->data) / PAGE);
    p->data = 0;
    p->used = 0;
    if (p->ip) p->ip->fifo = 0;
}

/* a pipe with no file open on it yet */
struct pipe *pipe_new(int *err)
{
    struct pipe *p = 0;
    for (long i = 0; !p; i++) {
        if (i >= ktab_len(&ptable) && ktab_grow(&ptable) < 0) { *err = -ENFILE; return 0; }
        struct pipe *q = (struct pipe *)ktab_at(&ptable, i);
        if (!q->used) p = q;
    }
    long fr = frame_alloc_raw();         /* filled before it is read */
    if (!fr) { *err = -ENOMEM; return 0; }
    kmemset((char *)p, 0, sizeof(struct pipe));
    p->data = P2V(fr * PAGE);
    p->used = 1;
    return p;
}

int pipe_alloc(struct file **rf, struct file **wf)
{
    int err;
    *rf = file_alloc();
    if (!*rf) return -ENFILE;
    *wf = file_alloc();
    if (!*wf) { file_close(*rf); return -ENFILE; }
    struct pipe *p = pipe_new(&err);
    if (!p) { file_close(*rf); file_close(*wf); return err; }
    p->readopen = 1;
    p->writeopen = 1;
    (*rf)->type = FD_PIPE;
    (*rf)->readable = 1;
    (*rf)->pipe = p;
    (*wf)->type = FD_PIPE;
    (*wf)->writable = 1;
    (*wf)->pipe = p;
    return 0;
}

static long pipe_read(struct file *f, struct pipe *p, long va, long n)
{
    if (p->nread == p->nwrite) {
        if (!p->writeopen) return 0;                  /* end of file once the writers are gone */
        if (f->nonblock) return -EAGAIN;
        sleep_on((long)&p->nread);
        return 0;
    }
    long done = 0;
    char tmp[243];
    while (done < n && p->nread < p->nwrite) {
        long k = 0;
        while (k < 243 && done + k < n && p->nread < p->nwrite) {
            tmp[k++] = p->data[p->nread % PIPESZ];
            p->nread++;
        }
        if (copyout(cur, va + done, tmp, k) < 0) return done ? done : -EFAULT;
        done += k;
    }
    wakeup((long)&p->nwrite);
    return done;
}

static long pipe_write(struct file *f, struct pipe *p, long va, long n)
{
    if (!p->readopen) { send_sig_self(SIGPIPE); return -EPIPE; }
    long space = PIPESZ - (p->nwrite - p->nread);
    if (space == 0) {
        if (f->nonblock) return -EAGAIN;
        sleep_on((long)&p->nwrite);
        return 0;
    }
    if (n > space) n = space;
    char tmp[243];
    long done = 0;
    while (done < n) {
        long k = n - done < 243 ? n - done : 243;
        if (copyin(cur, tmp, va + done, k) < 0) return done ? done : -EFAULT;
        for (long i = 0; i < k; i++) {
            p->data[p->nwrite % PIPESZ] = tmp[i];
            p->nwrite++;
        }
        done += k;
    }
    wakeup((long)&p->nread);
    return done;
}

/* poll() on a pipe's end. A FIFO's reader that opened with no writer
 * (O_NONBLOCK) sees no hangup until a writer has come, as on Linux */
/* the channels a pipe's end is woken on (poll's wait) */
int pipe_chans(struct file *f, long *c)
{
    c[0] = (long)&f->pipe->nread;
    c[1] = (long)&f->pipe->nwrite;
    return 2;
}

long pipe_poll(struct file *f)
{
    struct pipe *p = f->pipe;
    long r = 0;
    if (f->readable) {
        if (p->nwrite > p->nread) r += POLLIN;
        if (!p->writeopen && (!p->ip || f->gen < 0 || f->gen != p->wopens)) r += POLLHUP;
    }
    if (f->writable) {
        if (!p->readopen) r += POLLERR;
        else if (p->readopen && p->nwrite - p->nread < PIPESZ) r += POLLOUT;
    }
    return r;
}

long file_read(struct file *f, long va, long n)
{
    if (!f->readable) return -EBADF;
    if (f->type == FD_KQUEUE) return -EINVAL;
    if (f->type == FD_PIPE) return pipe_read(f, f->pipe, va, n);
    if (f->type == FD_SOCKET) return sock_read(f, va, n);
    struct inode *ip = f->ip;
    if (ip->type == T_DEV) return dev_read(f, va, n);
    long r = readi(ip, 1, va, f->off, n);
    if (r > 0) f->off += r;
    return r;
}

long file_write(struct file *f, long va, long n)
{
    if (!f->writable) return -EBADF;
    if (f->type == FD_PIPE) return pipe_write(f, f->pipe, va, n);
    if (f->type == FD_SOCKET) return sock_write(f, va, n);
    struct inode *ip = f->ip;
    if (ip->type == T_DEV) return dev_write(f, va, n);
    if (ip->type == T_DIR) return -EISDIR;
    if (f->append) f->off = ip->size;
    long r = writei(ip, 1, va, f->off, n);
    if (r > 0) f->off += r;
    return r;
}

/* a disk file of file system dev open for writing (a read-only remount must wait for it) */
int files_writing(int dev)
{
    for (long i = 0; i < ktab_len(&ftable); i++) {
        struct file *f = (struct file *)ktab_at(&ftable, i);
        if (f->ref > 0 && f->type == FD_INODE && f->writable && f->ip->dev == dev && f->ip->inum < PROC_INO &&
            f->ip->type != T_DEV)
            return 1;
    }
    return 0;
}
