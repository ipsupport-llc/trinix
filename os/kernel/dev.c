/* dev.c - character and block devices behind /dev, and poll().
 *
 *   major 1 console   2 null   3 zero   4 random (random.c)   5 disk (raw sectors)
 *         6 pty master   7 pty slave (pty.c)   8 /dev/tty, the controlling terminal
 *         9 bpf, the packet capture device
 *        10 mmcblk1p1, a board's SD boot partition (the FAT U-Boot loads
 *           Image from), raw, by bytes, for root only (bootfat(8))
 *        12 sda.., raw USB disks   13 ttyv0.., the screen's terminals (vt.c)
 *        14 mouse, the mice's records for moused (mouse.c)
 *        15 gpio, a board's pin header (gpio(4), arch_gpio_ioctl)
 *        16 i2c0, i2c5, I2C buses by number (i2c(4), arch_i2c_ioctl)
 *        17 pwm (pwm(4))   18 spi0 (spi(4))   19 crypto (crypto(4), any user, jails too)
 * The raw disk device addresses the disk in
 * trytes (block b starts at b * 2187); it is how a kernel built inside
 * trinix installs itself into the boot area (kinstall).
 */
#include "kernel.h"
#include "vport.h"

/* the terminal a file reads and writes: the console, a pty slave or
 * /dev/tty (a pty master is not one) */
struct tty *file_tty(struct file *f)
{
    if (f->type != FD_INODE || f->ip->type != T_DEV) return 0;
    long m = f->ip->major;
    if (m == DEV_CONSOLE || m == DEV_PTS || m == DEV_TTY || m == DEV_VT) return &ttys[f->tty];
    return 0;
}

/* a device file is being opened (sys_open; f->ip is set) */
long dev_open(struct file *f, long flags)
{
    long r = 0;
    long m = f->ip->major;
    if (jailed() && (m == DEV_DISK || m == DEV_CONSOLE || m == DEV_SDBOOT || m == DEV_BLOCK || m == DEV_VT || m == DEV_MOUSE || m == DEV_GPIO || m == DEV_I2C || m == DEV_PWM || m == DEV_SPI))
        return -EPERM;                  /* the host's */
    if ((m == DEV_SDBOOT || m == DEV_BLOCK) && (cur->uid != 0 || !blkdev_of(m, f->ip->minor)))
        return cur->uid != 0 ? -EACCES : -ENXIO;
    switch (f->ip->major) {
    case DEV_VPORT:
        if (jailed() || cur->uid) return -EPERM;
        r = vport_open(f->ip->minor);
        break;
    case DEV_CONSOLE: f->tty = 0; break;
    case DEV_PTM: case DEV_PTS: r = pty_open(f, flags); break;
    case DEV_BPF: net_config(); r = bpf_open(f); net_leave(); break;
    case DEV_MOUSE: r = mouse_open(f); break;
    case DEV_GPIO: r = !arch_gpio_present() ? -ENXIO : cur->uid != 0 ? -EACCES : 0; break;
    case DEV_I2C: r = !arch_i2c_present(f->ip->minor) ? -ENXIO : cur->uid != 0 ? -EACCES : 0; break;
    case DEV_PWM: r = !arch_pwm_present() ? -ENXIO : cur->uid != 0 ? -EACCES : 0; break;
    case DEV_SPI: r = !arch_spi_present() ? -ENXIO : cur->uid != 0 ? -EACCES : 0; break;
    case DEV_CRYPTO: r = arch_crypto_present() ? 0 : -ENXIO; break;
    case DEV_VT:
        if (f->ip->minor < 0 || f->ip->minor >= NVT || !vt_screen()) return -ENXIO;
        f->tty = VT_TTY(f->ip->minor);
        tty_open_ctty(&ttys[f->tty], flags);
        break;
    case DEV_TTY:
        if (cur->ctty < 0) return -ENXIO;
        f->tty = cur->ctty;
        if (f->tty > 0 && f->tty <= NPTY) {     /* a pty slave: counted as one */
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
    if (m == DEV_PTM || m == DEV_PTS || (m == DEV_TTY && f->tty > 0 && f->tty <= NPTY)) pty_close(f);
    if (m == DEV_BPF) { net_config(); bpf_close(f); net_leave(); }
    if (m == DEV_VPORT) vport_close(f->ip->minor);
    if (m == DEV_MOUSE) mouse_close(f);
    if (m == DEV_CRYPTO) arch_crypto_close((long)f);
    if (m == DEV_SDBOOT || m == DEV_BLOCK) {             /* a raw disk: what was written, onto the medium */
        struct blkdev *b = blkdev_of(m, f->ip->minor);
        if (b && b->unflushed) blkdev_flush(b);
    }
}


/* /dev/mmcblk1p1, /dev/sda, ...: bytes of a raw disk (blkdev.c), up
 * to 64 KiB of whole sectors at a time; a partial sector is read,
 * changed and written back. The disk is looked up on each call: a stick
 * may be gone by now. */
#define SEC 512
#define SEC_CHUNK 128                   /* 64 KiB a request at most (the disk's max may be less) */
static long sector_io(struct file *f, long va, long n, int write)
{
    static char sec[SEC * SEC_CHUNK];  /* under the kernel lock */
    struct blkdev *b = blkdev_of(f->ip->major, f->ip->minor);
    if (!b) return -ENXIO;
    if (write && blkdev_busy(b)) return -EBUSY;   /* past a mounted file system's buffer cache */
    long done = 0, end = b->sectors * SEC, err = 0, most = b->max < SEC_CHUNK ? b->max : SEC_CHUNK;
    while (done < n && f->off + done < end) {
        long off = f->off + done, s = off / SEC, o = off % SEC;
        long k = SEC * most - o;
        if (k > n - done) k = n - done;
        if (k > end - off) k = end - off;
        long count = (o + k + SEC - 1) / SEC;
        int partial = o || (o + k) % SEC;
        if ((!write || partial) && b->io(b, DISK_READ, s, count, sec) != 0) { err = -EIO; break; }
        if (write) {
            if (copyin(cur, sec + o, va + done, k) < 0) { err = -EFAULT; break; }
            if (b->io(b, DISK_WRITE, s, count, sec) != 0) { err = -EIO; break; }
        } else if (copyout(cur, va + done, sec + o, k) < 0) { err = -EFAULT; break; }
        done += k;
    }
    f->off += done;                     /* also before an error: what moved stays counted */
    if (write && done) b->unflushed = 1;   /* onto the medium at fsync, close or sync */
    if (done) return done;
    return err ? err : write && n ? -ENOSPC : 0;
}

/* the size of a raw disk device in bytes (lseek's SEEK_END), else -1 */
long dev_disk_bytes(struct inode *ip)
{
    struct blkdev *b = ip->type == T_DEV ? blkdev_of(ip->major, ip->minor) : 0;
    return b ? b->sectors * SEC : -1;
}

long dev_read(struct file *f, long va, long n)
{
    struct inode *ip = f->ip;
    long done = 0;
    switch (ip->major) {
    case DEV_CONSOLE: case DEV_PTS: case DEV_TTY: case DEV_VT: return tty_read(&ttys[f->tty], f, va, n);
    case DEV_VPORT: return vport_io(f, va, n, 0);
    case DEV_PTM: return pty_read(f, va, n);
    case DEV_NULL: return 0;
    case DEV_RANDOM: return random_read(va, n);
    case DEV_BPF: { net_read(); long r = bpf_read(f, va, n); net_leave(); return r; }
    case DEV_MOUSE: return mouse_read(f, va, n);
    case DEV_GPIO: case DEV_I2C: case DEV_PWM: case DEV_SPI: case DEV_CRYPTO: return -EINVAL;
    case DEV_SDBOOT: case DEV_BLOCK: return sector_io(f, va, n, 0);
    case DEV_ZERO:
        if (zeroout(cur, va, n) < 0) return -EFAULT;
        return n;
    case DEV_DISK:
        while (done < n) {
            long off = f->off + done, blk = off / BSIZE;
            if (blk >= mounts[0].sb.nblocks) break;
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
    case DEV_CONSOLE: case DEV_PTS: case DEV_TTY: case DEV_VT: return tty_write(&ttys[f->tty], f, va, n);
    case DEV_VPORT: return vport_io(f, va, n, 1);
    case DEV_PTM: return pty_write(f, va, n);
    case DEV_NULL: case DEV_ZERO: case DEV_RANDOM: return n;
    case DEV_BPF: { net_read(); long r = bpf_write(f, va, n); net_leave(); return r; }
    case DEV_MOUSE: case DEV_GPIO: case DEV_I2C: case DEV_PWM: case DEV_SPI: case DEV_CRYPTO: return -EINVAL;
    case DEV_SDBOOT: case DEV_BLOCK: return sector_io(f, va, n, 1);
    case DEV_DISK:
        if (cur->uid != 0) return -EACCES;
        while (done < n) {
            long off = f->off + done, blk = off / BSIZE;
            if (blk >= mounts[0].sb.nblocks) break;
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

long poll_ready(long fd, long events)
{
    struct file *f = fd_get(cur->tg, fd);
    long r = 0;
    if (!f) return POLLNVAL;
    struct tty *t = file_tty(f);
    if (f->type == FD_KQUEUE) {
        r = 0;                                  /* a kqueue in a poll: never ready (not kept up) */
    } else if (f->type == FD_PIPE) {
        r = pipe_poll(f);
    } else if (f->type == FD_SOCKET) {
        r = sock_poll(f, events);
    } else if (t) {
        r = tty_poll(t);
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_PTM) {
        r = pty_poll(f);
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_BPF) {
        net_read();
        r = bpf_poll(f);
        net_unlock();
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_MOUSE) {
        r = mouse_poll(f);
    } else if (f->ip->type == T_DEV && f->ip->major == DEV_VPORT) {
        r = vport_poll(f->ip->minor);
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

/* the channels fd's file is woken on, into cur->pchan; a file whose
 * channels are not known (or too many in all) makes the poll take any
 * wakeup, as every poll did before */
void poll_chans(long fd)
{
    struct file *f = fd_get(cur->tg, fd);
    long c[4];
    int k = -1;
    if (cur->npchan < 0 || !f) return;
    struct tty *t = file_tty(f);
    if (f->type == FD_KQUEUE) k = 0;
    else if (f->type == FD_PIPE) k = pipe_chans(f, c);
    else if (f->type == FD_SOCKET) k = sock_chans(f, c);
    else if (t) k = tty_chans(t, c);
    else if (f->ip->type == T_DEV && f->ip->major == DEV_PTM) k = pty_chans(f, c);
    else if (f->ip->type == T_DEV && f->ip->major == DEV_BPF) k = bpf_chans(f, c);
    else if (f->ip->type == T_DEV && f->ip->major == DEV_MOUSE) k = mouse_chans(f, c);
    else if (f->ip->type == T_DEV && f->ip->major == DEV_VPORT) {
        c[0] = vport_chan(f->ip->minor);
        k = 1;
    }
    if (k < 0 || cur->npchan + k > NPCHAN) { cur->npchan = -1; return; }
    for (int i = 0; i < k; i++) cur->pchan[cur->npchan++] = c[i];
}

/* poll(fds, n, timeout_ms): struct pollfd is three words: fd, events,
 * revents; n at most the soft RLIMIT_NOFILE, as on Linux. The array is
 * taken POLLCHUNK entries at a time and each chunk's revents written
 * back at once (a call that then sleeps runs again and rewrites them).
 * Sleeps on POLL_CHAN, roused by a wakeup() on one of its files'
 * channels (poll_chans). */
long sys_poll(long va, long n, long timeout)
{
    long pf[POLLCHUNK * 3];
    if (n < 0 || n > cur->tg->nofile_cur) return -EINVAL;
    long count = 0;
    cur->npchan = 0;
    for (long at = 0; at < n; at += POLLCHUNK) {
        long m = n - at < POLLCHUNK ? n - at : POLLCHUNK;
        if (copyin(cur, (char *)pf, va + at * (3 * WORD), m * (3 * WORD)) < 0) return -EFAULT;
        for (long i = 0; i < m; i++) {
            pf[i * 3 + 2] = pf[i * 3] < 0 ? 0 : poll_ready(pf[i * 3], pf[i * 3 + 1]);
            if (pf[i * 3 + 2]) count++;
            else if (pf[i * 3] >= 0) poll_chans(pf[i * 3]);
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
