/* blkdev.c - the disks drivers find (the SD card, NVMe, USB sticks) and
 * their partitions register here under a name, and dev.c reads and
 * writes them in 512-byte sectors through the entry. Each sits in a
 * slot of disks[]; its device number is DEV_BLOCK, minor slot + NBLKDEV
 * * generation (blkdev_minor), the generation counting the slot's
 * reuse, so a descriptor of a disk that went away (a stick pulled) does
 * not reach the next one in its slot. devfs.c makes /dev/NAME of each;
 * /proc/partitions lists them. */
#include "kernel.h"

static struct blkdev *disks[NBLKDEV];
static unsigned char gens[NBLKDEV];    /* a slot's reuses, modulo BLK_GENS */

static int add(struct blkdev *b)
{
    if (blkdev_find(b->name)) return -EEXIST;
    for (int i = 0; i < NBLKDEV; i++)
        if (!disks[i]) { disks[i] = b; gens[i] = (unsigned char)((gens[i] + 1) % BLK_GENS); return 0; }
    return -ENOSPC;
}

/* the minor of slot i's disk (below 256: sys/sysmacros.h), -1 when empty */
long blkdev_minor(int i)
{
    return i >= 0 && i < NBLKDEV && disks[i] ? i + (long)NBLKDEV * gens[i] : -1;
}

/* ---- partitions ----
 * A whole disk's MBR, or the GPT behind a protective MBR, names its
 * partitions; each is a block device of its own whose sectors are the
 * disk's from its first on: nvme0n1p1, mmcblk1p2 (a disk name that ends
 * in a digit takes a p), sda1. MBR: the four primary entries (no
 * extended ones); GPT: up to NPART entries. */
#define NPART 16
#define NPARTS 32
struct part { struct blkdev dev; struct blkdev *disk; long first; };
static struct part parts[NPARTS];

static long part_io(struct blkdev *b, long op, long sector, long count, void *buf)
{
    struct part *p = (struct part *)b->priv;
    if (sector < 0 || count < 1 || sector > b->sectors - count) return -1;
    return p->disk->io(p->disk, op, p->first + sector, count, buf);
}

static long part_iov(struct blkdev *b, long op, long sector, long npages, void **pages)
{
    struct part *p = (struct part *)b->priv;
    if (sector < 0 || npages < 1 || sector > b->sectors - npages * (PAGE / 512) || !p->disk->iov) return -1;
    return p->disk->iov(p->disk, op, p->first + sector, npages, pages);
}

static long part_start(struct blkdev *b, long op, long sector, long npages, void **pages)
{
    struct part *p = (struct part *)b->priv;
    if (sector < 0 || npages < 1 || sector > b->sectors - npages * (PAGE / 512) || !p->disk->start) return -1;
    return p->disk->start(p->disk, op, p->first + sector, npages, pages);
}

static long part_finish(struct blkdev *b, long tag)
{
    struct part *p = (struct part *)b->priv;
    return p->disk->finish ? p->disk->finish(p->disk, tag) : -1;
}

static long part_flush(struct blkdev *b) { return blkdev_flush(((struct part *)b->priv)->disk); }

long blkdev_flush(struct blkdev *b)
{
    if (!b) return 0;
    b->unflushed = 0;
    return b->flush ? b->flush(b) : 0;
}

long blkdev_flush_all(void)
{
    long r = 0;
    for (int i = 0; i < NBLKDEV; i++)
        if (disks[i] && disks[i]->unflushed && blkdev_flush(disks[i]) != 0) r = -1;
    return r;
}

struct blkdev *blkdev_root;

int blkdev_busy(struct blkdev *b)
{
    if (!b) return 0;
    if (b->mounted) return 1;
    for (int i = 0; i < NPARTS; i++)
        if (parts[i].disk && ((&parts[i].dev == b && parts[i].disk->mounted) ||
                              (parts[i].disk == b && parts[i].dev.mounted))) return 1;
    return 0;
}

static unsigned long le(unsigned char *p, int n)
{
    unsigned long v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

/* a partition is skipped, with a word, when it is outside the disk,
 * starts before reserved (the table's own sectors) or overlaps one of
 * the disk's taken before it: two names must never write the same sectors */
static void add_part(struct blkdev *disk, int n, unsigned long first, unsigned long count, unsigned long reserved)
{
    if (!count) return;
    int bad = first < reserved || first >= (unsigned long)disk->sectors || count > (unsigned long)disk->sectors - first;
    for (int i = 0; i < NPARTS && !bad; i++)
        if (parts[i].disk == disk && first < (unsigned long)(parts[i].first + parts[i].dev.sectors) &&
            (unsigned long)parts[i].first < first + count) bad = 1;
    if (bad) { kprintf("blkdev: %s: partition %d (sectors %lu+%lu) left out: outside the disk or overlapping\n",
                       disk->name, n, first, count); return; }
    struct part *p = 0;
    for (int i = 0; i < NPARTS && !p; i++) if (!parts[i].disk) p = &parts[i];
    if (!p) { kprintf("blkdev: no room for %s's partition %d\n", disk->name, n); return; }
    int len = (int)kstrlen(disk->name), digit = len && disk->name[len - 1] >= '0' && disk->name[len - 1] <= '9';
    if (len + 4 > (int)sizeof p->dev.name) return;
    kmemset(p, 0, sizeof *p);
    kmemcpy(p->dev.name, disk->name, len);
    if (digit) p->dev.name[len++] = 'p';
    if (n >= 10) p->dev.name[len++] = (char)('0' + n / 10);
    p->dev.name[len++] = (char)('0' + n % 10);
    p->dev.sectors = (long)count;
    p->dev.max = disk->max;
    p->dev.io = part_io;
    p->dev.iov = disk->iov ? part_iov : 0;
    p->dev.start = disk->start ? part_start : 0;
    p->dev.finish = disk->finish ? part_finish : 0;
    p->dev.flush = part_flush;
    p->dev.priv = p;
    p->disk = disk;
    p->first = (long)first;
    if (add(&p->dev) < 0) p->disk = 0;
}

static void read_partitions(struct blkdev *disk)
{
    static unsigned char s0[512], hdr[512], ent[512];   /* under the kernel lock */
    if (disk->io(disk, DISK_READ, 0, 1, s0) != 0 || s0[510] != 0x55 || s0[511] != 0xaa) return;
    int gpt = 0;
    for (int i = 0; i < 4; i++) if (s0[446 + 16 * i + 4] == 0xee) gpt = 1;
    if (!gpt) {
        for (int i = 0; i < 4; i++) {
            unsigned char *e = s0 + 446 + 16 * i;
            int type = e[4];
            if (!type || type == 5 || type == 0xf || type == 0x85) continue;   /* empty, extended */
            add_part(disk, i + 1, le(e + 8, 4), le(e + 12, 4), 1);
        }
        return;
    }
    if (disk->io(disk, DISK_READ, 1, 1, hdr) != 0) return;
    for (int i = 0; i < 8; i++) if (hdr[i] != (unsigned char)"EFI PART"[i]) return;
    unsigned long lba = le(hdr + 72, 8), count = le(hdr + 80, 4), size = le(hdr + 84, 4);
    if (size < 128 || size > 512 || 512 % size || lba < 2 || lba >= (unsigned long)disk->sectors) return;
    if (count > NPART) count = NPART;
    unsigned long reserved = lba + (count * size + 511) / 512;   /* the header and the entries */
    for (unsigned long i = 0; i < count; i++) {
        unsigned long at = i * size;
        if (at % 512 == 0 && disk->io(disk, DISK_READ, (long)(lba + at / 512), 1, ent) != 0) return;
        unsigned char *e = ent + at % 512;
        int used = 0;
        for (int k = 0; k < 16; k++) if (e[k]) used = 1;         /* the type GUID */
        unsigned long f = le(e + 32, 8), l = le(e + 40, 8);
        if (used && l >= f) add_part(disk, (int)i + 1, f, l - f + 1, reserved);
    }
}

/* BLKRRPART: read a whole disk's table again (fdisk changed it): its
 * partitions go and come back as the table now says; EBUSY while one is
 * mounted, EINVAL for a partition */
int blkdev_reread(struct blkdev *b)
{
    for (int i = 0; i < NPARTS; i++) if (&parts[i].dev == b) return -EINVAL;
    if (blkdev_busy(b)) return -EBUSY;
    for (int i = 0; i < NPARTS; i++)
        if (parts[i].disk == b) {
            for (int k = 0; k < NBLKDEV; k++) if (disks[k] == &parts[i].dev) disks[k] = 0;
            parts[i].disk = 0;
        }
    read_partitions(b);
    return 0;
}

int blkdev_register(struct blkdev *b)
{
    int r = add(b);
    if (r == 0 && b->partitions) read_partitions(b);
    return r;
}

void blkdev_unregister(struct blkdev *b)
{
    fs_disk_gone(b);                    /* a file system on it fails from now on */
    for (int i = 0; i < NPARTS; i++) if (parts[i].disk == b) fs_disk_gone(&parts[i].dev);
    for (int i = 0; i < NPARTS; i++)
        if (parts[i].disk == b) {
            for (int k = 0; k < NBLKDEV; k++) if (disks[k] == &parts[i].dev) disks[k] = 0;
            parts[i].disk = 0;
        }
    for (int i = 0; i < NBLKDEV; i++) if (disks[i] == b) disks[i] = 0;
}

struct blkdev *blkdev_find(char *name)
{
    for (int i = 0; i < NBLKDEV; i++) if (disks[i] && !kstrcmp(disks[i]->name, name)) return disks[i];
    return 0;
}

struct blkdev *blkdev_at(int i) { return i >= 0 && i < NBLKDEV ? disks[i] : 0; }

/* sda, sdb, ...: the first free one into name (at least 4 chars), 0 or -ENOSPC */
int blkdev_sd_name(char *name)
{
    for (int n = 0; n < 26; n++) {
        name[0] = 's'; name[1] = 'd'; name[2] = (char)('a' + n); name[3] = 0;
        if (!blkdev_find(name)) return 0;
    }
    return -ENOSPC;
}

struct blkdev *blkdev_of(long major, long minor)
{
    if (major == DEV_SDBOOT) return blkdev_find("mmcblk1p1");   /* a node an older install made */
    if (major != DEV_BLOCK || minor < 0) return 0;
    int i = (int)(minor % NBLKDEV);
    return blkdev_minor(i) == minor ? disks[i] : 0;
}
