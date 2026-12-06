/* dev.c - character and block devices behind /dev, and poll().
 *
 *   major 1 console   2 null   3 zero   4 random (random.c)   5 disk (raw sectors)
 *         6 pty master   7 pty slave (pty.c)   8 /dev/tty, the controlling terminal
 *         9 bpf, the packet capture device
 *        10 mmcblk1p1, a board's SD boot partition (the FAT U-Boot loads
 *           Image from), raw, by bytes, for root only (bootfat(8))
 * The raw disk device addresses the disk in
 * trytes (block b starts at b * 2187); it is how a kernel built inside
 * trinix installs itself into the boot area (kinstall).
 */
#include "kernel.h"

/* the terminal a file reads and writes: the console, a pty slave or
 * /dev/tty (a pty master is not one) */
struct tty *file_tty(struct file *f)
{
    if (f->type != FD_INODE || f->ip->type != T_DEV) return 0;
    long m = f->ip->major;
    if (m == DEV_CONSOLE || m == DEV_PTS || m == DEV_TTY) return &ttys[f->tty];
    return 0;
}

/* a device file is being opened (sys_open; f->ip is set) */
long dev_open(struct file *f, long flags)
{
    long r = 0;
    if (jailed() && (f->ip->major == DEV_DISK || f->ip->major == DEV_CONSOLE || f->ip->major == DEV_SDBOOT))
        return -EPERM;                  /* the host's */
    if (f->ip->major == DEV_SDBOOT && (cur->uid != 0 || arch_boot_sectors() == 0))
        return cur->uid != 0 ? -EACCES : -ENXIO;
    switch (f->ip->major) {
    case DEV_CONSOLE: f->tty = 0; break;
    case DEV_PTM: case DEV_PTS: r = pty_open(f, flags); break;
    case DEV_BPF: r = bpf_open(f); break;
    case DEV_TTY:
        if (cur->ctty < 0) return -ENXIO;
        f->tty = cur->ctty;
        if (f->tty > 0) {
            if (!ttys[f->tty].used) return -EIO;
            ttys[f->tty].slaves++;
        }
        break;
    }
    if (r == 0) f->devopen = 1;
    return r;
}

void dev_close(struct file *f)
{
    if (!f->devopen) return;
    long m = f->ip->major;
    if (m == DEV_PTM || m == DEV_PTS || (m == DEV_TTY && f->tty > 0)) pty_close(f);
    if (m == DEV_BPF) bpf_close(f);
}


/* /dev/mmcblk1p1: bytes of the boot partition, through one 512-byte sector
 * at a time (a partial sector is read, changed and written back) */
#define SDB_SECTOR 512
static long sdboot_io(struct file *f, long va, long n, int write)
{
    char sec[SDB_SECTOR];
    long done = 0, end = arch_boot_sectors() * SDB_SECTOR, err = 0;
    while (done < n && f->off + done < end) {
        long off = f->off + done, s = off / SDB_SECTOR, o = off % SDB_SECTOR, k = SDB_SECTOR - o;
        if (k > n - done) k = n - done;
        if (k > end - off) k = end - off;
        if ((!write || k < SDB_SECTOR) && arch_boot_sector(DISK_READ, s, sec) != 0) { err = -EIO; break; }
        if (write) {
            if (copyin(cur, sec + o, va + done, k) < 0) { err = -EFAULT; break; }
            if (arch_boot_sector(DISK_WRITE, s, sec) != 0) { err = -EIO; break; }
        } else if (copyout(cur, va + done, sec + o, k) < 0) { err = -EFAULT; break; }
        done += k;
    }
    f->off += done;                     /* also before an error: what moved stays counted */
    if (done) return done;
    return err ? err : write && n ? -ENOSPC : 0;
}

long dev_read(struct file *f, long va, long n)
{
    struct inode *ip = f->ip;
    char tmp[243];
    long done = 0;
    switch (ip->major) {
    case DEV_CONSOLE: case DEV_PTS: case DEV_TTY: return tty_read(&ttys[f->tty], f, va, n);
    case DEV_PTM: return pty_read(f, va, n);
    case DEV_NULL: return 0;
    case DEV_RANDOM: return random_read(va, n);
    case DEV_BPF: return bpf_read(f, va, n);
    case DEV_SDBOOT: return sdboot_io(f, va, n, 0);
    case DEV_ZERO:
        while (done < n) {
            long k = n - done < 243 ? n - done : 243;
            for (long i = 0; i < k; i++) tmp[i] = 0;
            if (copyout(cur, va + done, tmp, k) < 0) return done ? done : -EFAULT;
            done += k;
        }
        return n;
    case DEV_DISK:
        while (done < n) {
            long off = f->off + done, blk = off / BSIZE;
            if (blk >= sb.nblocks) break;
            long o = off % BSIZE, k = BSIZE - o;
            if (k > n - done) k = n - done;
            struct buf *b = bread(blk);
            int bad = copyout(cur, va + done, (char *)b->data + o, k) < 0;
            brelse(b);
            if (bad) return done ? done : -EFAULT;
            done += k;
        }
        f->off += done;
        return done;
    }
    return -ENXIO;
}

long dev_write(struct file *f, long va, long n)
{
    struct inode *ip = f->ip;
    long done = 0;
    switch (ip->major) {
    case DEV_CONSOLE: case DEV_PTS: case DEV_TTY: return tty_write(&ttys[f->tty], f, va, n);
    case DEV_PTM: return pty_write(f, va, n);
    case DEV_NULL: case DEV_ZERO: case DEV_RANDOM: return n;
    case DEV_BPF: return bpf_write(f, va, n);
    case DEV_SDBOOT: return sdboot_io(f, va, n, 1);
    case DEV_DISK:
        if (cur->uid != 0) return -EACCES;
        while (done < n) {
            long off = f->off + done, blk = off / BSIZE;
            if (blk >= sb.nblocks) break;
            long o = off % BSIZE, k = BSIZE - o;
            if (k > n - done) k = n - done;
            struct buf *b = bread(blk);
            int bad = copyin(cur, (char *)b->data + o, va + done, k) < 0;
            if (!bad) bwrite(b);
            brelse(b);
            if (bad) return done ? done : -EFAULT;
            done += k;
        }
        f->off += done;
        return done ? done : -ENOSPC;
    }
    return -ENXIO;
}

/* ---- poll ---- */

#define POLLCHUNK 81                    /* pollfds read and written at a time */

static long ready(long fd, long events)
{
    struct file *f = fd_get(cur->tg, fd);
    long r = 0;
    if (!f) return POLLNVAL;
    struct tty *t = file_tty(f);
    if (f->type == FD_PIPE) {
        r = pipe_poll(f);
    } else if (f->type == FD_SOCKET) {
        r = sock_poll(f, events);
    } else if (t) {
        r = tty_poll(t);
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_PTM) {
        r = pty_poll(f);
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_BPF) {
        r = bpf_poll(f);
    } else r = POLLIN + POLLOUT;
    /* report only what was asked for, plus the error conditions */
    long out = 0;
    if ((events / POLLIN) % 2 && (r / POLLIN) % 2) out += POLLIN;
    if ((events / POLLOUT) % 2 && (r / POLLOUT) % 2) out += POLLOUT;
    if ((r / POLLERR) % 2) out += POLLERR;
    if ((r / POLLHUP) % 2) out += POLLHUP;
    if ((r / POLLNVAL) % 2) out += POLLNVAL;
    return out;
}

/* poll(fds, n, timeout_ms): struct pollfd is three words: fd, events,
 * revents; n at most the soft RLIMIT_NOFILE, as on Linux. The array is
 * taken POLLCHUNK entries at a time and each chunk's revents written
 * back at once (a call that then sleeps runs again and rewrites them).
 * Sleeps on POLL_CHAN, which every wakeup() also rouses. */
long sys_poll(long va, long n, long timeout)
{
    long pf[POLLCHUNK * 3];
    if (n < 0 || n > cur->tg->nofile_cur) return -EINVAL;
    long count = 0;
    for (long at = 0; at < n; at += POLLCHUNK) {
        long m = n - at < POLLCHUNK ? n - at : POLLCHUNK;
        if (copyin(cur, (char *)pf, va + at * (3 * WORD), m * (3 * WORD)) < 0) return -EFAULT;
        for (long i = 0; i < m; i++) {
            pf[i * 3 + 2] = pf[i * 3] < 0 ? 0 : ready(pf[i * 3], pf[i * 3 + 1]);
            if (pf[i * 3 + 2]) count++;
        }
        if (copyout(cur, va + at * (3 * WORD), (char *)pf, m * (3 * WORD)) < 0) return -EFAULT;
    }
    if (count || timeout == 0 || (restarted && cur->timedout)) {
        cur->timedout = 0;
        cur->wake = 0;
        return count;
    }
    if (timeout > 0 && !cur->wake) cur->wake = clock_ms() + timeout;
    sleep_on(POLL_CHAN);
    return 0;
}
