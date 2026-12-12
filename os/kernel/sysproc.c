/* sysproc.c - more process calls: descriptor flags, sessions, ids.
 *
 *   65 fcntl(fd, cmd, arg)       F_DUPFD, F_GETFD/F_SETFD (FD_CLOEXEC),
 *                                F_GETFL/F_SETFL (O_NONBLOCK, O_APPEND),
 *                                F_GETLK/F_SETLK/F_SETLKW (flock.c), F_CLOSEM
 *   66 setsid()                  a new session and process group, no terminal
 *   67 getsid(pid)
 *   68 setresuid(r, e, s)        -1 leaves one as it is
 *   69 setresgid(r, e, s)
 *   70 corelimit(on)             RLIMIT_CORE as on/off; -1 asks
 *   76 rlimit(res, new, old)     getrlimit/setrlimit (fd.c)
 *   77 chroot(path)              the process's root directory (root only)
 *   78 getpriority(which, who)   20 - the lowest nice value of the processes
 *   79 setpriority(which, who, n)
 * (77-79 come through sysfile.c's sys_file.)
 */
#include "kernel.h"
#include "net.h"

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_CLOSEM 10
#define O_APPEND 1024
#define O_NONBLOCK 2048


static long sys_fcntl(long fd, long cmd, long arg)
{
    if (cmd == F_CLOSEM) {
        if (fd < 0) return -EBADF;
        for (long i = fd; i < cur->tg->nofile; i++) {
            struct file *f = fd_get(cur->tg, i);
            if (!f) continue;
            flock_close(f, cur->pid);
            file_close(f);
            fd_clear(cur->tg, i);
        }
        return 0;
    }
    struct file *f = fd_get(cur->tg, fd);
    if (!f) return -EBADF;
    switch (cmd) {
    case F_DUPFD:
    {
        if (arg < 0 || arg >= cur->tg->nofile_cur) return -EINVAL;
        long r = fd_alloc_from(f, arg);
        if (r >= 0) file_dup(f);
        return r;
    }
    case F_GETFD: return cur->tg->cloexec[fd] ? 1 : 0;
    case F_SETFD: cur->tg->cloexec[fd] = arg % 2 != 0; return 0;
    case F_GETFL: {
        long fl = f->readable && f->writable ? 2 : f->writable ? 1 : 0;
        int nb = f->type == FD_SOCKET ? f->sock->nonblock : f->nonblock;
        if (nb) fl += O_NONBLOCK;
        if (f->append) fl += O_APPEND;
        return fl;
    }
    case 5: case 6: case 7:           /* F_GETLK, F_SETLK, F_SETLKW */
        return flock_fcntl(f, cmd, arg);
    case F_SETFL:
        f->nonblock = (arg / O_NONBLOCK) % 2 != 0;
        if (f->type == FD_SOCKET) f->sock->nonblock = f->nonblock;
        f->append = (arg / O_APPEND) % 2 != 0;
        return 0;
    }
    return -EINVAL;
}

/* the caller leads a new session and process group, without a
 * controlling terminal; not for a process group leader */
static long sys_setsid(void)
{
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).pgid == cur->pid) return -EPERM;
    cur->sid = cur->pid;
    cur->pgid = cur->pid;
    cur->ctty = -1;
    return cur->pid;
}

/* may an unprivileged process take id v, given its real, effective
 * and saved ids? */
static int may(long v, int r, int e, int s) { return v == -1 || v == r || v == e || v == s; }

static long sys_setresuid(long r, long e, long s)
{
    if (cur->uid != 0 && !(may(r, cur->ruid, cur->uid, cur->suid) &&
                           may(e, cur->ruid, cur->uid, cur->suid) &&
                           may(s, cur->ruid, cur->uid, cur->suid))) return -EPERM;
    if (r != -1) cur->ruid = (int)r;
    if (e != -1) cur->uid = (int)e;
    if (s != -1) cur->suid = (int)s;
    return 0;
}

static long sys_setresgid(long r, long e, long s)
{
    if (cur->uid != 0 && !(may(r, cur->rgid, cur->gid, cur->sgid) &&
                           may(e, cur->rgid, cur->gid, cur->sgid) &&
                           may(s, cur->rgid, cur->gid, cur->sgid))) return -EPERM;
    if (r != -1) cur->rgid = (int)r;
    if (e != -1) cur->gid = (int)e;
    if (s != -1) cur->sgid = (int)s;
    return 0;
}

/* chroot(path): path becomes the process's root ("/" and the ".." of
 * the root, fs.c's namex_at); the working directory stays. Its path,
 * kept as text from the root (getcwd), loses the part that leads to the
 * new root, or is "/" when the directory lies outside it. That part is
 * the longest leading one that is the new root's inode: either text may
 * pass through symbolic links */
static long sys_chroot(long pva)
{
    char path[MAXPATH], pre[MAXPATH], rest[MAXPATH];
    int err = getpath(pva, path);
    if (err) return err;
    if (cur->uid != 0) return -EPERM;
    struct inode *ip = namei(path);
    if (!ip) return -namei_err;
    if (ip->type != T_DIR) { iput(ip); return -ENOTDIR; }
    struct tgroup *g = cur->tg;
    char *c = g->cwdpath;
    long n = kstrlen(c);
    safestrcpy(rest, "/", MAXPATH);
    for (long k = n; k >= 1; k--) {    /* "/a/b", "/a", then "/" (the old root) */
        if (k != n && k != 1 && c[k] != '/') continue;
        kmemcpy(pre, c, k);
        pre[k] = 0;
        struct inode *q = namei(pre);
        int same = q == ip;
        if (q) iput(q);
        if (!same) continue;
        safestrcpy(rest, k == 1 ? c : k == n ? "/" : c + k, MAXPATH);
        break;
    }
    safestrcpy(c, rest, MAXPATH);
    if (g->root) iput(g->root);
    g->root = ip;
    return 0;
}

/* get/setpriority: which 0 PRIO_PROCESS (who a pid), 1 PRIO_PGRP (a
 * process group), 2 PRIO_USER (a real uid); who 0 is the caller's own.
 * The nice value is the process's (struct tgroup); schedule() honours it */
int nice_any;                          /* a nice value other than 0 was ever set */

static int prio_match(struct proc *p, long which, long who)
{
    if (p->state == P_UNUSED || !p->tg || p->tid != p->pid || !jail_sees(p)) return 0;
    if (which == 0) return p->pid == (who ? who : cur->pid);
    if (which == 1) return p->pgid == (who ? who : cur->pgid);
    return p->ruid == (who ? who : cur->ruid);
}

static long sys_priority(long set, long which, long who, long n)
{
    long low = 20, r = -ESRCH;
    if (which < 0 || which > 2) return -EINVAL;
    if (n < -20) n = -20;
    if (n > 19) n = 19;
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (!prio_match(p, which, who)) continue;
        if (!set) { if (p->tg->nice < low) low = p->tg->nice; r = 0; continue; }
        if (cur->uid != 0 && cur->uid != p->uid && cur->uid != p->ruid) { r = -EPERM; continue; }
        if ((cur->uid != 0 || jailed()) && n < p->tg->nice) { r = -EACCES; continue; }   /* lowering it: root's on the host */
        p->tg->nice = (int)n;
        if (n) nice_any = 1;
        if (r == -ESRCH) r = 0;
    }
    if (!set && r == 0) return 20 - low;   /* 1..40: a negative result would be an error */
    return r;
}

long sys_proc2(long num, long a1, long a2, long a3)
{
    switch (num) {
    case 65: return sys_fcntl(a1, a2, a3);
    case 66: return sys_setsid();
    case 67: {
        struct proc *p = a1 ? find_pid(a1) : cur;
        return p && jail_sees(p) ? p->sid : -ESRCH;
    }
    case 68: return sys_setresuid(a1, a2, a3);
    case 69: return sys_setresgid(a1, a2, a3);
    case 70: {
        long old = !cur->nocore;
        if (a1 >= 0) cur->nocore = a1 == 0;
        return old;
    }
    case 76: return sys_rlimit(a1, a2, a3);
    case 77: return sys_chroot(a1);
    case 78: return sys_priority(0, a1, a2, 0);
    case 79: return sys_priority(1, a1, a2, a3);
    }
    return -ENOSYS;
}
