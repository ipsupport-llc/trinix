/* parts.c - blkdev.c's partitions on the host: an MBR disk, a GPT disk,
 * the names (nvme0n1p1, sda1), the bounds, and a disk taken away with
 * its partitions. Prints "blkdev ok". */
#include <assert.h>
#include <stdlib.h>
#include "kernel.h"

static unsigned char *mem;              /* the disk under test */
static long nsec;

static long mem_io(struct blkdev *b, long op, long sector, long count, void *buf)
{
    (void)b;
    if (sector < 0 || count < 1 || sector + count > nsec) return -1;
    if (op == DISK_READ) memcpy(buf, mem + sector * 512, count * 512);
    else memcpy(mem + sector * 512, buf, count * 512);
    return 0;
}

static void put32(unsigned char *p, unsigned long v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> 8 * i); }
static void put64(unsigned char *p, unsigned long v) { for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> 8 * i); }

static void mbr_entry(int i, int type, unsigned long first, unsigned long count)
{
    unsigned char *e = mem + 446 + 16 * i;
    e[4] = (unsigned char)type;
    put32(e + 8, first);
    put32(e + 12, count);
    mem[510] = 0x55;
    mem[511] = 0xaa;
}

int main(void)
{
    nsec = 100000;
    mem = calloc((size_t)nsec, 512);
    /* MBR: a FAT partition, a TFS one, an extended one (skipped), one past the end (skipped) */
    mbr_entry(0, 0x0c, 2048, 8192);
    mbr_entry(1, 0x83, 10240, 50000);
    mbr_entry(2, 0x05, 60240, 1000);
    mbr_entry(3, 0x83, 99000, 5000);
    /* (and one overlapping p2 would be left out as the GPT's entry 6 below) */
    struct blkdev nv = { "nvme0n1", 0, 8, mem_io, 0, 1 };
    nv.sectors = nsec;
    assert(blkdev_register(&nv) == 0);
    struct blkdev *p1 = blkdev_find("nvme0n1p1"), *p2 = blkdev_find("nvme0n1p2");
    assert(p1 && p2 && p1->sectors == 8192 && p2->sectors == 50000);
    assert(!blkdev_find("nvme0n1p3") && !blkdev_find("nvme0n1p4"));
    unsigned char s[512], t[512];
    memset(s, 0x5a, sizeof s);
    assert(p2->io(p2, DISK_WRITE, 3, 1, s) == 0);
    assert(mem[(10240 + 3) * 512] == 0x5a && mem[(10240 + 3) * 512 + 511] == 0x5a);
    assert(p2->io(p2, DISK_READ, 3, 1, t) == 0 && !memcmp(s, t, 512));
    assert(p2->io(p2, DISK_READ, 50000, 1, t) < 0 && p2->io(p2, DISK_READ, -1, 1, t) < 0);
    assert(p2->io(p2, DISK_READ, 49999, 2, t) < 0);
    blkdev_unregister(&nv);
    assert(!blkdev_find("nvme0n1") && !blkdev_find("nvme0n1p1") && !blkdev_find("nvme0n1p2"));

    /* GPT: a protective MBR, the header at LBA 1, 128-byte entries from LBA 2 */
    memset(mem, 0, (size_t)nsec * 512);
    mbr_entry(0, 0xee, 1, (unsigned long)nsec - 1);
    unsigned char *h = mem + 512;
    memcpy(h, "EFI PART", 8);
    put64(h + 72, 2);
    put32(h + 80, 128);
    put32(h + 84, 128);
    unsigned long ranges[3][2] = { { 2048, 4095 }, { 4096, 20479 }, { 0, 0 } };
    for (int i = 0; i < 3; i++) {
        unsigned char *e = mem + 1024 + 128 * i;
        if (!ranges[i][0]) continue;
        e[0] = (unsigned char)(0x10 + i);             /* a type GUID */
        put64(e + 32, ranges[i][0]);
        put64(e + 40, ranges[i][1]);
    }
    unsigned char *e5 = mem + 1024 + 128 * 4;         /* entry 5, after an empty one */
    e5[0] = 0x77;
    put64(e5 + 32, 30000);
    put64(e5 + 40, 39999);
    unsigned char *e6 = mem + 1024 + 128 * 5;         /* entry 6 overlaps entry 2: left out */
    e6[0] = 0x66;
    put64(e6 + 32, 5000);
    put64(e6 + 40, 5999);
    unsigned char *e7 = mem + 1024 + 128 * 6;         /* entry 7 over the table itself: left out */
    e7[0] = 0x67;
    put64(e7 + 32, 1);
    put64(e7 + 40, 100);
    struct blkdev sd = { "", 0, 8, mem_io, 0, 1 };
    sd.sectors = nsec;
    strcpy(sd.name, "sda");
    assert(blkdev_register(&sd) == 0);
    struct blkdev *a1 = blkdev_find("sda1"), *a2 = blkdev_find("sda2"), *a5 = blkdev_find("sda5");
    assert(a1 && a2 && a5 && !blkdev_find("sda3") && !blkdev_find("sda4"));
    assert(!blkdev_find("sda6") && !blkdev_find("sda7"));
    assert(a1->sectors == 2048 && a2->sectors == 16384 && a5->sectors == 10000);
    int slot = -1;
    for (int i = 0; i < NBLKDEV; i++) if (blkdev_at(i) == &sd) slot = i;
    long minor = blkdev_minor(slot);
    assert(slot >= 0 && minor >= 0 && minor < 256 && blkdev_of(DEV_BLOCK, minor) == &sd);
    a2->mounted = 1;                                  /* a mounted partition: it and its disk are busy */
    assert(blkdev_busy(a2) && blkdev_busy(&sd) && !blkdev_busy(a1));
    a2->mounted = 0;
    blkdev_unregister(&sd);
    assert(!blkdev_find("sda1") && !blkdev_find("sda5"));
    assert(!blkdev_of(DEV_BLOCK, minor));            /* the old number reaches nothing... */
    assert(blkdev_register(&sd) == 0);
    assert(!blkdev_of(DEV_BLOCK, minor) && blkdev_find("sda1"));   /* ...nor the disk back in that slot */
    blkdev_unregister(&sd);

    /* no MBR signature: the disk alone */
    memset(mem, 0, 1024);
    struct blkdev bare = { "mmcblk1", 0, 8, mem_io, 0, 1 };
    bare.sectors = nsec;
    assert(blkdev_register(&bare) == 0 && !blkdev_find("mmcblk1p1"));
    puts("blkdev ok");
    return 0;
}
