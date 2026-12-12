/* fd.c - a process's descriptor table and RLIMIT_NOFILE (docs/OS.md
 * "Limits").
 *
 * The table is shared by the threads of a process (struct tgroup). Its
 * first NOFILE0 slots are inside the tgroup, so most processes take no
 * memory for it; a descriptor beyond them moves the table to frames
 * (a pointer and a char for FD_CLOEXEC per slot),
 * which grow the same way when needed and go back at exit.
 *
 * A descriptor is valid up to the table's size; the soft limit is
 * checked only where one is handed out (open, dup, dup2's target,
 * F_DUPFD, pipe, socket, accept), so lowering it leaves the open ones
 * alone. Only root raises the hard limit, and never above fs.nr_open.
 *
 *   76 rlimit(res, new, old)   RLIMIT_NOFILE (7) and RLIMIT_CORE (4):
 *                              new and old are {cur, max} or 0
 */
#include "kernel.h"

#define RLIMIT_CORE_ 4
#define RLIMIT_NOFILE_ 7

long nr_open = NR_OPEN_CAP;             /* fs.nr_open: the hard limit's ceiling (root raises up to it) */

void fd_init(struct tgroup *g)
{
    g->ofile = g->ofile0;
    g->cloexec = g->cloexec0;
    g->nofile = NOFILE0;
    g->nofile_frames = 0;
    g->nofile_cur = NOFILE_SOFT;
    g->nofile_max = NOFILE_HARD;
}

struct file *fd_get(struct tgroup *g, long fd)
{
    return g && fd >= 0 && fd < g->nofile ? g->ofile[fd] : 0;
}

/* make slot fd exist: 0, or -ENOMEM */
long fd_room(struct tgroup *g, long fd)
{
    if (fd < g->nofile) return 0;
    long nf = 1;
    long slot = sizeof(struct file *) + sizeof(char);
    while (nf * PAGE / slot <= fd) nf++;
    long cap = nf * PAGE / slot;
    char *base = frames_alloc((int)nf);
    if (!base) return -ENOMEM;
    struct file **of = (struct file **)base;
    char *ce = (char *)base + cap * sizeof(struct file *);
    for (long i = 0; i < g->nofile; i++) { of[i] = g->ofile[i]; ce[i] = g->cloexec[i]; }
    if (g->nofile_frames) frames_release(g->ofile, g->nofile_frames);
    g->ofile = of;
    g->cloexec = ce;
    g->nofile = cap;
    g->nofile_frames = nf;
    return 0;
}

/* the lowest free descriptor from `from` on, below the soft limit */
long fd_alloc_from(struct file *f, long from)
{
    struct tgroup *g = cur->tg;
    for (long i = from; i < g->nofile_cur; i++) {
        if (i >= g->nofile && fd_room(g, i) < 0) return -ENOMEM;
        if (!g->ofile[i]) {
            g->ofile[i] = f;
            g->cloexec[i] = 0;
            return i;
        }
    }
    return -EMFILE;
}

int fdalloc(struct file *f) { return (int)fd_alloc_from(f, 0); }

void fd_clear(struct tgroup *g, long fd)
{
    g->ofile[fd] = 0;
    g->cloexec[fd] = 0;
}

/* the highest open descriptor, -1 for none */
long fd_top(struct tgroup *g)
{
    long top = -1;
    for (long i = 0; i < g->nofile; i++) if (g->ofile[i]) top = i;
    return top;
}

/* fork: g (fresh from tg_alloc, its table already fd_room'ed to
 * from's top) gets copies of from's descriptors and limits */
void fd_fork(struct tgroup *g, struct tgroup *from)
{
    for (long i = 0; i < from->nofile && i < g->nofile; i++)
        if (from->ofile[i]) {
            g->ofile[i] = file_dup(from->ofile[i]);
            g->cloexec[i] = from->cloexec[i];
        }
    g->nofile_cur = from->nofile_cur;
    g->nofile_max = from->nofile_max;
}

/* the process ends (or never started): close everything, free the table */
void fd_closeall(struct tgroup *g)
{
    for (long i = 0; i < g->nofile; i++)
        if (g->ofile[i]) { file_close(g->ofile[i]); g->ofile[i] = 0; }
    if (g->nofile_frames) frames_release(g->ofile, g->nofile_frames);
    g->ofile = g->ofile0;
    g->cloexec = g->cloexec0;
    g->nofile = NOFILE0;
    g->nofile_frames = 0;
}

/* exec: FD_CLOEXEC descriptors close */
void fd_exec(struct tgroup *g)
{
    for (long i = 0; i < g->nofile; i++)
        if (g->cloexec[i] && g->ofile[i]) { flock_close(g->ofile[i], cur->pid); file_close(g->ofile[i]); fd_clear(g, i); }
}

long sys_rlimit(long res, long nva, long ova)
{
    struct tgroup *g = cur->tg;
    long o[2], n[2];
    if (res == RLIMIT_NOFILE_) { o[0] = g->nofile_cur; o[1] = g->nofile_max; }
    else if (res == RLIMIT_CORE_) { o[0] = cur->nocore ? 0 : RLIM_INF; o[1] = RLIM_INF; }
    else return -EINVAL;
    if (nva) {
        if (copyin(cur, (char *)n, nva, sizeof n) < 0) return -EFAULT;
        if (n[0] < 0 || n[1] < 0 || n[0] > n[1]) return -EINVAL;
        if (res == RLIMIT_CORE_) cur->nocore = n[0] == 0;   /* on or off; the hard limit stays unlimited */
        else {
            if ((n[1] > g->nofile_max && (cur->uid != 0 || jailed())) || n[1] > nr_open) return -EPERM;
            g->nofile_cur = n[0];
            g->nofile_max = n[1];
        }
    }
    if (ova && copyout(cur, ova, (char *)o, sizeof o) < 0) return -EFAULT;
    return 0;
}
