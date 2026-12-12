/* tests/blkdev/kernel.h - what os/kernel/blkdev.c takes from the real
 * kernel.h, for the host: the block device interface (as in kernel.h;
 * the suite fails to build if blkdev.c needs more) and libc in place of
 * the kernel's string calls. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#define NBLKDEV 40
#define BLK_GENS 6
#define DISK_READ 0
#define DISK_WRITE 1
#define DEV_SDBOOT 10
#define DEV_BLOCK 12
#define PAGE 4096
struct blkdev {
    char name[12];
    long sectors;
    int max;
    long (*io)(struct blkdev *b, long op, long sector, long count, void *buf);
    void *priv;
    int partitions;
    long (*flush)(struct blkdev *b);
    int mounted;
    int unflushed;
    long (*iov)(struct blkdev *b, long op, long sector, long npages, void **pages);
    /* the same request started, not waited for: a tag (>= 0) finish
     * takes, or -1 (do it with iov); finish waits for it: 0 or -1. 0
     * when the driver has one request at a time */
    long (*start)(struct blkdev *b, long op, long sector, long npages, void **pages);
    long (*finish)(struct blkdev *b, long tag);
};
int blkdev_register(struct blkdev *b);
void blkdev_unregister(struct blkdev *b);
struct blkdev *blkdev_find(char *name);
struct blkdev *blkdev_at(int i);
struct blkdev *blkdev_of(long major, long minor);
long blkdev_minor(int i);
long blkdev_flush(struct blkdev *b);
long blkdev_flush_all(void);
int blkdev_busy(struct blkdev *b);
extern struct blkdev *blkdev_root;
#define kprintf printf
static void fs_disk_gone(struct blkdev *b) { (void)b; }
#define kmemcpy(d, s, n) memcpy(d, s, n)
#define kmemset(d, c, n) memset(d, c, n)
#define kstrlen(s) ((long)strlen(s))
#define kstrcmp(a, b) strcmp(a, b)
