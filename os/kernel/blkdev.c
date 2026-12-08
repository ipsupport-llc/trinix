/* blkdev.c - raw disks other than the root: what drivers find (the SD's
 * boot partition, USB sticks) registers here under a name, and dev.c
 * reads and writes them in 512-byte sectors through the entry. A device
 * file names its disk by major and minor: DEV_SDBOOT is mmcblk1p1,
 * DEV_BLOCK minor n is sd followed by the n-th letter (sda, sdb, ...).
 * /proc/partitions lists them. */
#include "kernel.h"

static struct blkdev *disks[NBLKDEV];

int blkdev_register(struct blkdev *b)
{
    if (blkdev_find(b->name)) return -EEXIST;
    for (int i = 0; i < NBLKDEV; i++)
        if (!disks[i]) { disks[i] = b; return 0; }
    return -ENOSPC;
}

void blkdev_unregister(struct blkdev *b)
{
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
    char name[4] = "sda";
    if (major == DEV_SDBOOT) return blkdev_find("mmcblk1p1");
    if (major != DEV_BLOCK || minor < 0 || minor >= 26) return 0;
    name[2] = (char)('a' + minor);
    return blkdev_find(name);
}
