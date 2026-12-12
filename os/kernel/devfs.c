/* devfs.c - /dev: the device files of what the kernel has.
 *
 * /dev is an ordinary directory on disk, like /proc; lookups and its
 * listing are answered here, from what is there now: the fixed devices
 * (console, null, zero, random, urandom, disk, tty, bpf), log (a link
 * to syslogd's socket, /var/run/log), the pty
 * masters and slaves (/dev/ptyN, /dev/pts/N), the screen's terminals
 * when a screen is attached (ttyvN), and every registered disk and
 * partition by its name (blkdev.c: nvme0n1, nvme0n1p2, mmcblk1p1, sda).
 * Nothing on the disk under /dev is seen while this kernel runs (an
 * older kernel booted from the other slot still finds its own nodes
 * there); nothing is made, renamed or changed in /dev (procfs.c's
 * is_proc covers it).
 *
 * Its files are virtual inodes after procfs's (DEV_INO + n, n an index
 * below): a disk's number takes its slot and the slot's generation, so
 * a name that is a different disk now is a different inode.
 */
#include "kernel.h"
#include "vport.h"
#include "vt.h"

long dev_root_ino;                      /* /dev on disk */

#define N_PTS   0                       /* /dev/pts */
#define N_CRYPTO 93                     /* /dev/crypto, when the machine has an engine */
#define N_PWM   94                      /* /dev/pwm and /dev/spi0, when the board has them */
#define N_SPI0  95
#define N_I2C0  96                      /* /dev/i2c0 and /dev/i2c5, when the board has them */
#define N_I2C5  97
#define N_GPIO  98                      /* /dev/gpio, when the board has a pin header */
#define N_LOG   99                      /* /dev/log, a link to syslogd's socket */
#define LOG_TARGET "/var/run/log"
#define N_FIXED 1                       /* + index into fixed[] */
#define N_PTY   100                     /* + pty */
#define N_PTSN  200                     /* /dev/pts/N: + N */
#define N_VT    300                     /* + screen terminal */
#define N_PORTS 350                     /* /dev/vport */
#define N_PORT  351                     /* + port id */
#define N_BLK   400                     /* + slot + NBLKDEV * generation */
#define N_END   (N_BLK + NBLKDEV * BLK_GENS)

/* modes, owners and times set on a node (chmod, chown: a terminal's
 * owner, screen's pty), in memory: until the reboot */
static struct { char set; long mode, uid, gid, mtime; } attr[N_END];

static const struct { char *name; long major, minor, mode; } fixed[] = {
    { "console", DEV_CONSOLE, 0, 0600 }, { "null", DEV_NULL, 0, 0666 }, { "zero", DEV_ZERO, 0, 0666 },
    { "random", DEV_RANDOM, 0, 0666 }, { "urandom", DEV_RANDOM, 0, 0666 }, { "disk", DEV_DISK, 0, 0600 },
    { "tty", DEV_TTY, 0, 0666 }, { "bpf", DEV_BPF, 0, 0600 }, { "mouse", DEV_MOUSE, 0, 0600 },
};
#define NFIXED ((long)(sizeof fixed / sizeof fixed[0]))

int devfs_ino(long ino) { return ino >= DEV_INO && ino < DEV_INO + N_END; }

int devfs_dir(struct inode *ip)
{
    return ip && ip->dev == 0 && ((dev_root_ino && ip->inum == dev_root_ino) || ip->inum == DEV_INO + N_PTS ||
                                  ip->inum == DEV_INO + N_PORTS);
}

/* does index n name something now? */
static int present(long n)
{
    if (n == N_PORTS) {
        for (int i = 0; i < NVPORT; i++) if (vport_name(i)) return 1;
        return 0;
    }
    if (n >= N_PORT && n < N_PORT + NVPORT) return vport_name(n - N_PORT) != 0;
    if (n == N_PTS || n == N_LOG) return 1;
    if (n >= N_FIXED && n < N_FIXED + NFIXED) return 1;
    if (n >= N_PTY && n < N_PTY + NPTY) return 1;
    if (n >= N_PTSN && n < N_PTSN + NPTY) return 1;
    if (n >= N_VT && n < N_VT + NVT) return vt_screen();
    if (n == N_GPIO) return arch_gpio_present();
    if (n == N_I2C0 || n == N_I2C5) return arch_i2c_present(n == N_I2C0 ? 0 : 5);
    if (n == N_PWM) return arch_pwm_present();
    if (n == N_CRYPTO) return arch_crypto_present();
    if (n == N_SPI0) return arch_spi_present();
    if (n >= N_BLK && n < N_END) return blkdev_minor((int)((n - N_BLK) % NBLKDEV)) == n - N_BLK;
    return 0;
}

static long blk_index(int slot) { long m = blkdev_minor(slot); return m < 0 ? -1 : N_BLK + m; }

void devfs_fill(struct inode *ip)
{
    long n = ip->inum - DEV_INO;
    ip->nlink = 1;
    ip->size = 0;
    ip->mtime = epoch();
    ip->uid = 0;
    ip->gid = 0;
    ip->type = T_DEV;
    ip->mode = 0666;
    ip->major = ip->minor = 0;
    if (n == N_PTS || n == N_PORTS) { ip->type = T_DIR; ip->mode = 0755; }
    else if (n >= N_PORT && n < N_PORT + NVPORT) { ip->major = DEV_VPORT; ip->minor = n - N_PORT; ip->mode = 0600; }
    else if (n == N_LOG) { ip->type = T_SYMLINK; ip->mode = 0777; ip->size = kstrlen(LOG_TARGET); }
    else if (n >= N_FIXED && n < N_FIXED + NFIXED) {
        ip->major = fixed[n - N_FIXED].major;
        ip->minor = fixed[n - N_FIXED].minor;
        ip->mode = fixed[n - N_FIXED].mode;
    } else if (n >= N_PTY && n < N_PTY + NPTY) { ip->major = DEV_PTM; ip->minor = n - N_PTY; }
    else if (n >= N_PTSN && n < N_PTSN + NPTY) { ip->major = DEV_PTS; ip->minor = n - N_PTSN; }
    else if (n >= N_VT && n < N_VT + NVT) { ip->major = DEV_VT; ip->minor = n - N_VT; ip->mode = 0600; }
    else if (n == N_GPIO) { ip->major = DEV_GPIO; ip->mode = 0600; }
    else if (n == N_I2C0 || n == N_I2C5) { ip->major = DEV_I2C; ip->minor = n == N_I2C0 ? 0 : 5; ip->mode = 0600; }
    else if (n == N_PWM) { ip->major = DEV_PWM; ip->mode = 0600; }
    else if (n == N_CRYPTO) { ip->major = DEV_CRYPTO; ip->mode = 0666; }
    else if (n == N_SPI0) { ip->major = DEV_SPI; ip->mode = 0600; }
    else if (n >= N_BLK && n < N_END) { ip->major = DEV_BLOCK; ip->minor = n - N_BLK; ip->mode = 0600; }
    if (n >= 0 && n < N_END && attr[n].set) {
        ip->mode = attr[n].mode;
        ip->uid = attr[n].uid;
        ip->gid = attr[n].gid;
        ip->mtime = attr[n].mtime;
    }
    ip->valid = 1;
}

/* a device node whose mode, owner and time may change (iupdate keeps them here) */
int devfs_node(struct inode *ip) { return ip && ip->dev == 0 && devfs_ino(ip->inum) && ip->type == T_DEV; }

void devfs_save(struct inode *ip)
{
    long n = ip->inum - DEV_INO;
    if (!devfs_node(ip) || n < 0 || n >= N_END) return;
    attr[n].set = 1;
    attr[n].mode = ip->mode;
    attr[n].uid = ip->uid;
    attr[n].gid = ip->gid;
    attr[n].mtime = ip->mtime;
}

static void num(char *out, const char *prefix, long v)
{
    char rev[16];
    long k = 0, t = 0;
    while (prefix[k]) { out[k] = prefix[k]; k++; }
    do { rev[t++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (t > 0) out[k++] = rev[--t];
    out[k] = 0;
}

/* the name of index n into out (DIRSIZ), 0 when n is not a name in /dev (0), pts (1) or vport (2) */
static int name_of(long n, int pts, char *out)
{
    if (!present(n)) return 0;
    if (pts == 2) {
        if (n < N_PORT || n >= N_PORT + NVPORT) return 0;
        safestrcpy(out, vport_name(n - N_PORT), DIRSIZ);
        return 1;
    }
    if (pts) {
        if (n < N_PTSN || n >= N_PTSN + NPTY) return 0;
        num(out, "", n - N_PTSN);
        return 1;
    }
    if (n == N_PORTS) { safestrcpy(out, "vport", DIRSIZ); return 1; }
    if (n == N_PTS) { safestrcpy(out, "pts", DIRSIZ); return 1; }
    if (n == N_LOG) { safestrcpy(out, "log", DIRSIZ); return 1; }
    if (n == N_GPIO) { safestrcpy(out, "gpio", DIRSIZ); return 1; }
    if (n == N_I2C0 || n == N_I2C5) { safestrcpy(out, n == N_I2C0 ? "i2c0" : "i2c5", DIRSIZ); return 1; }
    if (n == N_PWM) { safestrcpy(out, "pwm", DIRSIZ); return 1; }
    if (n == N_CRYPTO) { safestrcpy(out, "crypto", DIRSIZ); return 1; }
    if (n == N_SPI0) { safestrcpy(out, "spi0", DIRSIZ); return 1; }
    if (n >= N_FIXED && n < N_FIXED + NFIXED) { safestrcpy(out, (char *)fixed[n - N_FIXED].name, DIRSIZ); return 1; }
    if (n >= N_PTY && n < N_PTY + NPTY) { num(out, "pty", n - N_PTY); return 1; }
    if (n >= N_VT && n < N_VT + NVT) { num(out, "ttyv", n - N_VT); return 1; }
    if (n >= N_BLK && n < N_END) {
        struct blkdev *b = blkdev_at((int)((n - N_BLK) % NBLKDEV));
        if (!b) return 0;
        safestrcpy(out, b->name, DIRSIZ);
        return 1;
    }
    return 0;
}

/* the names of a directory in listing order: the fixed ones, then the disks by slot */
static long nth(int pts, long i)
{
    static const long ranges[][2] = { { N_PTS, N_PTS + 1 }, { N_FIXED, N_FIXED + NFIXED }, { N_CRYPTO, N_GPIO + 1 },
                                      { N_LOG, N_LOG + 1 }, { N_PTY, N_PTY + NPTY }, { N_PTSN, N_PTSN + NPTY },
                                      { N_VT, N_VT + NVT }, { N_PORTS, N_PORT + NVPORT } };
    for (int r = 0; r < 8; r++)
        for (long n = ranges[r][0]; n < ranges[r][1]; n++) {
            char nm[DIRSIZ];
            if (name_of(n, pts, nm) && i-- == 0) return n;
        }
    if (pts) return -1;
    for (int s = 0; s < NBLKDEV; s++) {
        long n = blk_index(s);
        if (n >= 0 && i-- == 0) return n;
    }
    return -1;
}

struct inode *devfs_lookup(struct inode *dp, char *name)
{
    int pts = dp->inum == DEV_INO + N_PORTS ? 2 : dp->inum == DEV_INO + N_PTS;
    if (!kstrcmp(name, ".")) return idup(dp);
    if (!kstrcmp(name, "..")) {
        if (pts) return iget(dev_root_ino);
        /* /dev's parent on disk: its own .. entry, read the ordinary way */
        char de[DIRENT];
        for (long off = 0; off < dp->size; off += DIRENT) {
            if (readi_disk(dp, (long)de, off, DIRENT) != DIRENT) break;
            if (getword(de) && !kstrcmp(de + WORD, "..")) return iget(getword(de));
        }
        return iget(ROOTINO);
    }
    char nm[DIRSIZ];
    for (long i = 0; ; i++) {
        long n = nth(pts, i);
        if (n < 0) return 0;
        if (name_of(n, pts, nm) && !kstrcmp(nm, name)) return iget(DEV_INO + n);
    }
}

/* the listing: put(name, ino) for ., .., then each name */
void devfs_list(struct inode *dp, void (*put)(char *, long))
{
    int pts = dp->inum == DEV_INO + N_PORTS ? 2 : dp->inum == DEV_INO + N_PTS;
    put(".", dp->inum);
    if (pts) put("..", dev_root_ino);
    else {
        struct inode *up = devfs_lookup(dp, "..");
        put("..", up ? up->inum : ROOTINO);
        if (up) iput(up);
    }
    char nm[DIRSIZ];
    for (long i = 0; ; i++) {
        long n = nth(pts, i);
        if (n < 0) break;
        if (name_of(n, pts, nm)) put(nm, DEV_INO + n);
    }
}

/* the text of /dev/log, the one link */
long devfs_read(struct inode *ip, int user, long dst, long off, long n)
{
    if (ip->inum != DEV_INO + N_LOG) return -EINVAL;
    long len = kstrlen(LOG_TARGET);
    if (off < 0 || off >= len) return 0;
    if (n > len - off) n = len - off;
    if (user) return copyout(cur, dst, LOG_TARGET + off, n) < 0 ? -EFAULT : n;
    kmemcpy((char *)dst, LOG_TARGET + off, n);
    return n;
}

void devfs_init(void)
{
    struct inode *ip = namei("/dev");
    if (ip && ip->type == T_DIR) dev_root_ino = ip->inum;
    if (ip) iput(ip);
}
