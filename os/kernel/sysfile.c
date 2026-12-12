/* sysfile.c - file-related system calls (numbers: docs/OS.md). */
#include "kernel.h"

#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  64
#define O_EXCL   128
#define O_NOFOLLOW 131072
#define O_TRUNC  512
#define O_APPEND 1024
#define O_NONBLOCK 2048
#define O_CLOEXEC 524288

static struct file *getf(long fd) { return fd_get(cur->tg, fd); }

int getpath(long va, char *buf)
{
    int r = copyinstr(cur, buf, va, MAXPATH);
    if (r == -1) return -EFAULT;
    if (r == -2) return -ENAMETOOLONG;
    if (!buf[0]) return -ENOENT;
    return 0;
}

static struct inode *create_x(char *path, long type, long major, long minor, long mode, int excl, int *err);
#define create_mode(path, type, major, minor, mode, err) create_x(path, type, major, minor, mode, 0, err)

static struct inode *create(char *path, long type, long major, long minor, int *err)
{
    return create_mode(path, type, major, minor, type == T_DIR ? 0777 : 0666, err);
}

/* a regular file for the kernel itself (core dumps) */
struct inode *kcreate_file(char *path, long mode, int *err)
{
    return create_mode(path, T_FILE, 0, 0, mode, err);
}

/* a new node of another type (bind()'s T_SOCK): -EEXIST if the path is taken */
struct inode *kcreate_node(char *path, long type, long mode, int *err)
{
    return create_mode(path, type, 0, 0, mode, err);
}

/* a device node (mknod, fifo.c) */
struct inode *kcreate_dev(char *path, long major, long minor, long mode, int *err)
{
    return create_mode(path, T_DEV, major, minor, mode, err);
}

/* make path a new inode of type; an existing regular file or device is
 * returned instead for T_FILE unless excl (O_CREAT|O_EXCL: EEXIST for
 * anything there, a symbolic link included, in the same lookup) */
static struct inode *create_x(char *path, long type, long major, long minor, long mode, int excl, int *err)
{
    char name[DIRSIZ];
    struct inode *dp = nameiparent(path, name), *ip;
    *err = 0;
    if (is_proc(dp)) { iput(dp); *err = -EACCES; return 0; }   /* nothing is made in /proc */
    if (dp && mounts[dp->dev].ro && dp->inum < PROC_INO) {   /* creating on a read-only file system */
        struct inode *ex = dirlookup(dp, name, 0);
        if (ex) iput(ex);
        else { iput(dp); *err = -EROFS; return 0; }
    }
    if (!dp) { *err = -namei_err; return 0; }
    ip = dirlookup(dp, name, 0);
    if (ip) {
        iput(dp);
        if (type == T_FILE && !excl && (ip->type == T_FILE || ip->type == T_DEV)) return ip;
        iput(ip);
        *err = -EEXIST;
        return 0;
    }
    if (!permitted(dp, 2) || !permitted(dp, 1)) { iput(dp); *err = -EACCES; return 0; }
    ip = ialloc(dp->dev, type);
    if (!ip) { iput(dp); *err = -ENOSPC; return 0; }
    ip->nlink = 1;
    ip->mode = type == T_SYMLINK ? 0777 : mode - (__and(mode, cur->umask));
    ip->uid = cur->uid;
    ip->gid = cur->gid;
    ip->major = major;
    ip->minor = minor;
    iupdate(ip);
    int r = 0;
    if (type == T_DIR) {
        r = dirlink(ip, ".", ip->inum);
        if (!r) r = dirlink(ip, "..", dp->inum);
    }
    if (!r) r = dirlink(dp, name, ip->inum);
    if (r < 0) {
        ip->nlink = 0;
        iupdate(ip);
        iput(ip);
        iput(dp);
        *err = r;
        return 0;
    }
    if (type == T_DIR) { dp->nlink++; iupdate(dp); }
    iput(dp);
    return ip;
}

static long open_file(long pva, long flags, long mode)
{
    char path[MAXPATH];
    struct inode *ip;
    int created = 0, err = 0, acc = (int)(flags % 4);
    if (cur->fifo_ip) {                    /* this open again after its FIFO wait: the same inode */
        ip = idup(cur->fifo_ip);
        goto opened;
    }
    if ((err = getpath(pva, path)) != 0) return err;
    if ((flags & O_CREAT) && (flags & O_EXCL)) {   /* a new file or EEXIST, never through a link */
        ip = create_x(path, T_FILE, 0, 0, mode, 1, &err);
        if (!ip) return err;
        created = 1;
    } else if (flags & O_NOFOLLOW) {               /* the last component must not be a link */
        ip = namei_nofollow(path);
        if (ip && ip->type == T_SYMLINK) { iput(ip); return -ELOOP; }
        if (!ip && (flags & O_CREAT) && namei_err == ENOENT) {
            ip = create_mode(path, T_FILE, 0, 0, mode, &err);
            if (!ip) return err;
            created = 1;
        } else if (!ip) return -namei_err;
    } else if ((flags & O_CREAT) && (ip = namei(path)) != 0) {
        /* exists (possibly through a symlink) */
    } else if (flags & O_CREAT) {
        ip = create_mode(path, T_FILE, 0, 0, mode, &err);
        if (!ip) return err;
        created = 1;
    } else {
        ip = namei(path);
        if (!ip) return -namei_err;
    }
    if (ip->type == T_SOCK) { iput(ip); return -ENXIO; }     /* a socket is connected to, not opened */
    if (ip->type == T_DIR && acc != 0) { iput(ip); return -EISDIR; }
    if ((acc != 0 || (flags & O_TRUNC)) && fs_ro_inode(ip)) { iput(ip); return -EROFS; }
    if (!created && ((acc != O_WRONLY && !permitted(ip, 4)) ||
                     ((acc == O_WRONLY || acc == O_RDWR) && !permitted(ip, 2)))) {
        iput(ip);
        return -EACCES;
    }
opened:;
    struct file *f = file_alloc();
    if (!f) { iput(ip); return -ENFILE; }
    f->type = FD_INODE;
    f->ip = ip;
    f->readable = acc != O_WRONLY;
    f->writable = acc == O_WRONLY || acc == O_RDWR;
    f->append = (flags & O_APPEND) != 0;
    f->nonblock = (flags & O_NONBLOCK) != 0;
    /* the descriptor first: a FIFO's peer must not be woken by an open
     * that then fails for want of one */
    int fd = fdalloc(f);
    if (fd < 0) { file_close(f); return fd; }
    if ((ip->type == T_FIFO && ((err = (int)fifo_attach(f, ip)) < 0 || blocked)) ||
        (ip->type == T_DEV && (err = (int)dev_open(f, flags)) < 0)) {
        fd_clear(cur->tg, fd);
        file_close(f);
        return err;
    }
    cur->tg->cloexec[fd] = (flags & O_CLOEXEC) != 0;
    if ((flags & O_TRUNC) && f->writable && ip->type == T_FILE) itrunc(ip);
    return fd;
}

static long sys_open(long pva, long flags, long mode)
{
    long r = open_file(pva, flags, mode);
    if (cur->fifo_ip && !blocked) fifo_cancel(cur);   /* a FIFO's wait that did not end in a file */
    return r;
}

/* normalize a path against the cwd into out (absolute, no . or ..) */
int path_join(char *base, char *arg, char *out)
{
    char tmp[MAXPATH * 2];
    long n = 0;
    if (arg[0] != '/') {
        safestrcpy(tmp, base, MAXPATH);
        n = kstrlen(tmp);
        tmp[n++] = '/';
    }
    safestrcpy(tmp + n, arg, MAXPATH);
    long o = 0;
    char *p = tmp;
    out[0] = '/';
    o = 1;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char *s = p;
        while (*p && *p != '/') p++;
        long len = p - s;
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (o > 1) {
                o--;
                while (o > 1 && out[o - 1] != '/') o--;
                if (o > 1) o--;
                if (o == 0) o = 1;
            }
            continue;
        }
        if (o + (o > 1) + len >= MAXPATH) return -ENAMETOOLONG;   /* the slash, the name and the NUL fit */
        if (o > 1) out[o++] = '/';
        kmemcpy(out + o, s, len);
        o += len;
    }
    out[o] = 0;
    return 0;
}

static long sys_chdir(long pva)
{
    char path[MAXPATH], norm[MAXPATH];
    int err = getpath(pva, path);
    if (err) return err;
    struct inode *ip = namei(path);
    if (!ip) return -namei_err;
    if (ip->type != T_DIR) { iput(ip); return -ENOTDIR; }
    if (!permitted(ip, 1)) { iput(ip); return -EACCES; }
    if (path_join(cur->tg->cwdpath, path, norm) < 0) { iput(ip); return -ENAMETOOLONG; }
    iput(cur->tg->cwd);
    cur->tg->cwd = ip;
    safestrcpy(cur->tg->cwdpath, norm, MAXPATH);
    return 0;
}

static long stat_inode(struct inode *ip, long va)
{
    long st[9];
    st[0] = 1 + ip->dev;                /* the file system (mounts[]) */
    st[1] = ip->inum;
    st[2] = ip->type;
    st[3] = ip->nlink;
    st[4] = ip->type == T_DEV ? ip->major * 256 + ip->minor : ip->size;   /* a device: its number */
    st[5] = ip->mtime;
    st[6] = ip->mode;
    st[7] = ip->uid;
    st[8] = ip->gid;
    if (copyout(cur, va, (char *)st, sizeof st) < 0) return -EFAULT;
    return 0;
}

static long sys_link(long ova, long nva)
{
    char op[MAXPATH], np[MAXPATH], name[DIRSIZ];
    int err;
    if ((err = getpath(ova, op)) != 0) return err;
    if ((err = getpath(nva, np)) != 0) return err;
    struct inode *ip = namei(op);
    if (!ip) return -ENOENT;
    if (ip->type == T_DIR || is_proc(ip)) { iput(ip); return -EPERM; }   /* no link to a file of /proc */
    struct inode *dp = nameiparent(np, name);
    if (!dp) { iput(ip); return -namei_err; }
    if (!permitted(dp, 2) || is_proc(dp)) { iput(dp); iput(ip); return -EACCES; }
    if (dp->dev != ip->dev) { iput(dp); iput(ip); return -EXDEV; }   /* a link stays in its file system */
    err = dirlink(dp, name, ip->inum);
    iput(dp);
    if (err == 0) { ip->nlink++; iupdate(ip); }
    iput(ip);
    return err;
}

static long sys_symlink(long tva, long lva)
{
    char target[MAXPATH], lp[MAXPATH];
    int err;
    if ((err = getpath(tva, target)) != 0) return err;
    if ((err = getpath(lva, lp)) != 0) return err;
    struct inode *ip = create(lp, T_SYMLINK, 0, 0, &err);
    if (!ip) return err;
    if (ip->type != T_SYMLINK) { iput(ip); return -EEXIST; }
    writei(ip, 0, (long)target, 0, kstrlen(target));
    iput(ip);
    return 0;
}

static long sys_readlink(long pva, long buf, long n)
{
    char path[MAXPATH], t[MAXPATH];
    int err;
    if ((err = getpath(pva, path)) != 0) return err;
    struct inode *ip = namei_nofollow(path);
    if (!ip) return -ENOENT;
    if (ip->type != T_SYMLINK) { iput(ip); return -EINVAL; }
    long k = ip->size < n ? ip->size : n;
    if (k > MAXPATH) k = MAXPATH;
    readi(ip, 0, (long)t, 0, k);
    iput(ip);
    if (copyout(cur, buf, t, k) < 0) return -EFAULT;
    return k;
}

/* chown and fchown: root gives files away; the owner may only keep the
 * owner and set the group to its own or the one it has (POSIX "chown
 * restricted": chown -R me ~ succeeds); -1 leaves either as it is */
static long chown_inode(struct inode *ip, long uid, long gid)
{
    int self = cur->uid == ip->uid && (uid < 0 || uid == ip->uid) &&
               (gid < 0 || gid == ip->gid || gid == cur->gid);
    if (cur->uid != 0 && !self) return -EPERM;
    if (uid >= 0) ip->uid = uid;
    if (gid >= 0) ip->gid = gid;
    ip->mode = ip->mode % 1024;                       /* drop setuid/setgid */
    iupdate(ip);
    return 0;
}

long sys_file(long num, long a1, long a2, long a3)
{
    struct file *f, *rf, *wf;
    int err, fd;
    /* calls that change the file system: not on a read-only root */
    if (root_ro && (num == 16 || num == 28 || num == 30 || num == 46 || num == 47 ||
                    (num >= 50 && num <= 54) || num == 80))
        return -EROFS;
    switch (num) {
    case 3:
        if (!(f = getf(a1))) return -EBADF;
        if (a3 < 0) return -EINVAL;
        return file_read(f, a2, a3);
    case 4:
        if (!(f = getf(a1))) return -EBADF;
        if (a3 < 0) return -EINVAL;
        return file_write(f, a2, a3);
    case 5: return sys_open(a1, a2, a3);
    case 6:
        if (!(f = getf(a1))) return -EBADF;
        fd_clear(cur->tg, a1);
        flock_close(f, cur->pid);
        file_close(f);
        return 0;
    case 12:
        if (!(f = getf(a1))) return -EBADF;
        fd = fdalloc(f);
        if (fd >= 0) file_dup(f);
        return fd;
    case 13: {
        int fds[2];                                   /* pipe(int fds[2]) */
        if ((err = pipe_alloc(&rf, &wf)) < 0) return err;
        fds[0] = fdalloc(rf);
        if (fds[0] < 0) { file_close(rf); file_close(wf); return fds[0]; }
        fds[1] = fdalloc(wf);
        if (fds[1] < 0) { fd_clear(cur->tg, fds[0]); file_close(rf); file_close(wf); return fds[1]; }
        if (copyout(cur, a1, (char *)fds, sizeof fds) < 0) {
            fd_clear(cur->tg, fds[0]);
            fd_clear(cur->tg, fds[1]);
            file_close(rf);
            file_close(wf);
            return -EFAULT;
        }
        return 0;
    }
    case 14: return sys_chdir(a1);
    case 15: {
        char path[MAXPATH];
        if ((err = getpath(a1, path)) != 0) return err;
        struct inode *ip = create_mode(path, T_DIR, 0, 0, a2 > 0 ? a2 : 0777, &err);
        if (!ip) return err;
        iput(ip);
        return 0;
    }
    case 16: return sys_unlink(a1);
    case 17: {
        if (!(f = getf(a1))) return -EBADF;
        if (f->type == FD_INODE || (f->type == FD_PIPE && f->ip)) return stat_inode(f->ip, a2);
        long st[9];
        kmemset((char *)st, 0, sizeof st);
        st[2] = f->type == FD_SOCKET ? 6 : 4;         /* T_SOCK, T_FIFO (libc typebits) */
        st[6] = 0600;
        st[7] = cur->uid;
        st[8] = cur->gid;
        if (copyout(cur, a2, (char *)st, sizeof st) < 0) return -EFAULT;
        return 0;
    }
    case 21:
        if (!(f = getf(a1))) return -EBADF;
        if (f->type != FD_INODE) return -ESPIPE;
        if (f->ip->type == T_DEV && f->ip->major != DEV_DISK && dev_disk_bytes(f->ip) < 0) return -ESPIPE;
        if (a3 == 0) f->off = a2;
        else if (a3 == 1) f->off += a2;
        else if (a3 == 2) f->off = (dev_disk_bytes(f->ip) >= 0 ? dev_disk_bytes(f->ip) : f->ip->size) + a2;
        else return -EINVAL;
        if (f->off < 0) f->off = 0;
        return f->off;
    case 22: {
        long n = kstrlen(cur->tg->cwdpath) + 1;
        if (a2 < n) return -EINVAL;
        if (copyout(cur, a1, cur->tg->cwdpath, n) < 0) return -EFAULT;
        return n - 1;
    }
    case 26:
        if (!(f = getf(a1)) || a2 < 0 || a2 >= cur->tg->nofile_cur) return -EBADF;
        if (a1 == a2) return a2;
        if ((err = (int)fd_room(cur->tg, a2)) < 0) return err;
        if (cur->tg->ofile[a2]) { flock_close(cur->tg->ofile[a2], cur->pid); file_close(cur->tg->ofile[a2]); }
        cur->tg->ofile[a2] = file_dup(f);
        cur->tg->cloexec[a2] = 0;
        return a2;
    case 28: return sys_rename(a1, a2);
    case 77: case 78: case 79: return sys_proc2(num, a1, a2, a3);   /* chroot, get/setpriority */
    case 80: return sys_mknod(a1, a2, a3);                          /* fifo.c */
    case 81:                                                        /* flock(fd, op) */
        if (!(f = getf(a1))) return -EBADF;
        return flock_file(f, a2);
    case 82:                                   /* fsync(fd), -1: sync(); the whole disk either way (bio.c) */
        if (a1 != -1 && !(f = getf(a1))) return -EBADF;
        if (a1 != -1 && f->type == FD_INODE && dev_disk_bytes(f->ip) >= 0)   /* a raw disk: its cache */
            return blkdev_flush(blkdev_of(f->ip->major, f->ip->minor)) == 0 ? 0 : -EIO;
        if (a1 != -1 && (f->type != FD_INODE || (f->ip->type == T_DEV && f->ip->major != DEV_DISK))) return -EINVAL;
        if (a1 == -1 && blkdev_flush_all() != 0) { bflush(); return -EIO; }
        return bflush();
    case 46: case 47: case 49: {
        char path[MAXPATH];
        if ((err = getpath(a1, path)) != 0) return err;
        struct inode *ip = namei(path);
        if (!ip) return -namei_err;
        long r = 0;
        if (num != 49 && is_proc(ip) && !devfs_node(ip)) { iput(ip); return -EPERM; }   /* /proc's modes and owners are the kernel's */
        if (num == 46) {                              /* chmod */
            if (cur->uid != 0 && cur->uid != ip->uid) r = -EPERM;
            else { ip->mode = a2 % 4096; iupdate(ip); }
        } else if (num == 47) {                       /* chown */
            r = chown_inode(ip, a2, a3);
        } else {                                      /* access, by the real ids */
            int su = cur->uid, sg = cur->gid;
            cur->uid = cur->ruid;
            cur->gid = cur->rgid;
            if ((a2 / 4 % 2 && !permitted(ip, 4)) || (a2 / 2 % 2 && !permitted(ip, 2)) ||
                (a2 % 2 && !permitted(ip, 1))) r = -EACCES;
            cur->uid = su;
            cur->gid = sg;
        }
        iput(ip);
        return r;
    }
    case 109: return sys_kqueue();                    /* kqueue.c */
    case 110: return sys_kevent(a1, a2);
    case 108:                                         /* fchown(fd, uid, gid) */
        if (!(f = getf(a1)) || f->type != FD_INODE) return -EBADF;
        if (is_proc(f->ip) && !devfs_node(f->ip)) return -EPERM;
        return chown_inode(f->ip, a2, a3);
    case 50:                                          /* ftruncate */
        if (!(f = getf(a1))) return -EBADF;
        if (f->type != FD_INODE || f->ip->type != T_FILE || !f->writable || is_proc(f->ip)) return -EINVAL;
        return itrunc_to(f->ip, a2);
    case 51: {                                        /* truncate */
        char path[MAXPATH];
        if ((err = getpath(a1, path)) != 0) return err;
        struct inode *ip = namei(path);
        if (!ip) return -namei_err;
        long r = ip->type != T_FILE ? -EISDIR : !permitted(ip, 2) || is_proc(ip) ? -EACCES : itrunc_to(ip, a2);
        iput(ip);
        return r;
    }
    case 52: case 54: {                               /* utime(path, mtime), chmod by fd */
        struct inode *ip;
        if (num == 54) {
            if (!(f = getf(a1)) || f->type != FD_INODE) return -EBADF;
            ip = idup(f->ip);
        } else {
            char path[MAXPATH];
            if ((err = getpath(a1, path)) != 0) return err;
            ip = namei(path);
            if (!ip) return -namei_err;
        }
        long r = 0;
        if ((cur->uid != 0 && cur->uid != ip->uid) || (is_proc(ip) && !devfs_node(ip))) r = -EPERM;
        else if (num == 52) { ip->mtime = a2 >= 0 ? a2 : epoch(); iupdate(ip); }
        else { ip->mode = a2 % 4096; iupdate(ip); }
        iput(ip);
        return r;
    }
    case 53:                                          /* futimens(fd, mtime) */
        if (!(f = getf(a1)) || f->type != FD_INODE) return -EBADF;
        if ((cur->uid != 0 && cur->uid != f->ip->uid) || (is_proc(f->ip) && !devfs_node(f->ip))) return -EPERM;
        f->ip->mtime = a2 >= 0 ? a2 : epoch();
        iupdate(f->ip);
        return 0;
    case 30: return sys_link(a1, a2);
    case 31: return sys_symlink(a1, a2);
    case 32: return sys_readlink(a1, a2, a3);
    case 33:                                          /* lstat(path, st) */
    case 102: {                                       /* stat(path, st): following a last symlink */
        char path[MAXPATH];
        if ((err = getpath(a1, path)) != 0) return err;
        struct inode *ip = num == 102 ? namei(path) : namei_nofollow(path);
        if (!ip) return -ENOENT;
        long r = stat_inode(ip, a2);
        iput(ip);
        return r;
    }
    case 29: {
        if (!(f = getf(a1))) return -EBADF;
        if (f->type == FD_SOCKET) return sock_ioctl(f, a2, a3);
        if (f->type == FD_KQUEUE) return -ENOTTY;
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_BPF) {
            net_config();
            long result = bpf_ioctl(f, a2, a3);
            net_leave();
            return result;
        }
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_MOUSE && f->devopen) return mouse_ioctl(f, a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_GPIO && f->devopen)
            return cur->uid != 0 || jailed() ? -EPERM : arch_gpio_ioctl(a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_I2C && f->devopen)
            return cur->uid != 0 || jailed() ? -EPERM : arch_i2c_ioctl(f->ip->minor, a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && (f->ip->major == DEV_PWM || f->ip->major == DEV_SPI) && f->devopen)
            return cur->uid != 0 || jailed() ? -EPERM :
                   f->ip->major == DEV_PWM ? arch_pwm_ioctl(a2, a3) : arch_spi_ioctl(a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_CRYPTO && f->devopen)
            return arch_crypto_ioctl((long)f, a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_BLOCK && a2 == BLKRRPART) {
            struct blkdev *b = blkdev_of(f->ip->major, f->ip->minor);
            if (cur->uid != 0) return -EPERM;
            if (!b) return -ENXIO;
            blkdev_flush(b);                          /* the new table on the medium first */
            return blkdev_reread(b);
        }
        if (a2 == 21537) {                            /* FIONBIO */
            long on;
            if (copyin(cur, (char *)&on, a3, WORD) < 0) return -EFAULT;
            f->nonblock = on != 0;
            return 0;
        }
        struct tty *t = file_tty(f);
        if (t) return tty_ioctl(t, f, a2, a3);
        if (f->type == FD_INODE && f->ip->type == T_DEV && f->ip->major == DEV_PTM) return pty_ioctl(f, a2, a3);
        return -ENOTTY;
    }
    }
    return -ENOSYS;
}

/* mount(path, flags, device) (<sys/mount.h>): with MNT_ATTACH mount the
 * TFS on block device `device` on directory path (MNT_RDONLY: read-only);
 * with MNT_DETACH unmount the file system whose root path is (MNT_FORCE:
 * its disk is gone); else remount the file system whose root path is
 * read-only (MNT_RDONLY) or read-write. Root only, not in a jail. */
long sys_mount(long pva, long flags, long dva)
{
    char path[MAXPATH];
    int err = getpath(pva, path);
    if (err) return err;
    if (cur->uid != 0 || jailed()) return -EPERM;
    struct inode *ip = namei(path);
    if (!ip) return -namei_err;
    if (flags & MNT_ATTACH) {           /* mount the TFS on device dva on path */
        char dpath[MAXPATH];
        struct inode *dp = 0;
        long r = path[0] != '/' ? -EINVAL : getpath(dva, dpath);
        if (!r && !(dp = namei(dpath))) r = -namei_err;
        struct blkdev *b = dp && dp->type == T_DEV ? blkdev_of(dp->major, dp->minor) : 0;
        if (!r && !b) r = -ENOTBLK;
        if (!r) r = fs_mount(b, ip, path, (int)(flags & MNT_RDONLY));
        if (dp) iput(dp);
        iput(ip);
        return r < 0 ? r : 0;
    }
    int dev = ip->dev;
    long inum = ip->inum;
    iput(ip);
    if (inum != ROOTINO) return -EINVAL;
    if (flags & MNT_DETACH) return dev ? fs_unmount(dev, (int)(flags & MNT_FORCE)) : -EBUSY;
    if (dev) return fs_remount(dev, (int)(flags & MNT_RDONLY));
    if (flags == 1) {
        if (root_ro) return 0;
        if (files_writing(0)) return -EBUSY;
        root_ro = 1;
        fs_setstate(1);
        kprintf("trinix: / remounted read-only (clean)\n");
    } else {
        if (!root_ro) return 0;
        root_ro = 0;
        fs_setstate(0);
        kprintf("trinix: / remounted read-write\n");
    }
    return 0;
}
