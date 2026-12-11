/* disk.c - x86-64's root disk: a virtio-blk PCI device if there
 * is one, else target 0, LUN 0 on a virtio-scsi controller
 * (Proxmox's default "VirtIO SCSI single"), over the modern or
 * legacy virtio interface (virtio.c). One queue, polling, one
 * request at a time under the big kernel lock. Queue and request
 * memory are physical for the device: frames from frames_alloc
 * and kernel statics, turned back with V2P.
 *
 * A self-booting disk (mkboot.py) is partitioned: an MBR, the
 * loader in the reserved sectors, the TFS in partition 1 (type
 * 0x9F). The file system then sees the partition as the disk; a
 * bare TFS image (the suites' -kernel boots) has no MBR. */
#include "../../kernel.h"

#ifdef __x86_64__
#include "virtio.h"

#define BLK_FLUSH 512                   /* VIRTIO_BLK_F_FLUSH (feature 9) */

static struct vio dv;                   /* the device found */
static struct vioq dq;
static int dkind;                       /* 0 none yet, 1 blk, 2 scsi, -1 none */
static long dblocks = -1;               /* the TFS's size in 4096-byte blocks */
static long dpart;                      /* its first block on the device */
static long ddev_blocks;                /* the whole device's blocks */
static long blk_hdr[2];                 /* {u32 type, u32 ioprio, u64 sector} */
static unsigned char blk_statusb;

/* one virtio-blk block in or out (device blocks); 0 = well */
static long blk_io1(long op, long blk, char *buf)
{
    if (blk < 0 || blk >= ddev_blocks) return -1;
    int wr = op == DISK_WRITE;
    blk_hdr[0] = wr ? 1 : 0;
    blk_hdr[1] = blk * 8;
    blk_statusb = (unsigned char)-1;
    dq.desc[0].addr = V2P((char *)blk_hdr);
    dq.desc[0].len = 16;
    dq.desc[0].flags = VD_NEXT;
    dq.desc[0].next = 1;
    dq.desc[1].addr = V2P(buf);
    dq.desc[1].len = 4096;
    dq.desc[1].flags = VD_NEXT + (wr ? 0 : VD_WRITE);
    dq.desc[1].next = 2;
    dq.desc[2].addr = V2P((char *)&blk_statusb);
    dq.desc[2].len = 1;
    dq.desc[2].flags = VD_WRITE;
    dq.desc[2].next = 0;
    dq.avail[2 + dq.avail[1] % dq.qsz] = 0;
    dq.avail[1]++;
    vio_notify(&dv, &dq);
    long t0 = arch_clock_ms();
    while (dq.usedf[1] == dq.last_used)
        if (arch_clock_ms() - t0 > 10000) return -1;
    VQ_SEEN(dq);
    vio_ack(&dv);
    return blk_statusb == 0 ? 0 : -1;
}

/* a virtio-blk flush (type 4), when the feature was negotiated */
static long blk_flush(void)
{
    if (!(dv.feat & BLK_FLUSH)) return 0;   /* nothing negotiated: as before */
    blk_hdr[0] = 4;
    blk_hdr[1] = 0;
    blk_statusb = (unsigned char)-1;
    dq.desc[0].addr = V2P((char *)blk_hdr);
    dq.desc[0].len = 16;
    dq.desc[0].flags = VD_NEXT;
    dq.desc[0].next = 1;
    dq.desc[1].addr = V2P((char *)&blk_statusb);
    dq.desc[1].len = 1;
    dq.desc[1].flags = VD_WRITE;
    dq.desc[1].next = 0;
    dq.avail[2 + dq.avail[1] % dq.qsz] = 0;
    dq.avail[1]++;
    vio_notify(&dv, &dq);
    long t0 = arch_clock_ms();
    while (dq.usedf[1] == dq.last_used)
        if (arch_clock_ms() - t0 > 10000) return -1;
    VQ_SEEN(dq);
    vio_ack(&dv);
    return blk_statusb == 0 ? 0 : -1;
}

static long dev_io(long op, long blk, char *buf);   /* below, either kind */

/* the partition of a self-booting disk becomes the disk the
 * file system sees */
static void part_probe(void)
{
    static char probe[4096], bb[4096];   /* block 0 (the MBR's), the partition's boot block */
    dblocks = ddev_blocks;
    if (ddev_blocks > 300 && dev_io(DISK_READ, 0, probe) == 0 &&
        (unsigned char)probe[510] == 0x55 && (unsigned char)probe[511] == 0xAA &&
        (unsigned char)probe[446 + 4] == 0x9F) {
        long lba = 0, nsec = 0;
        kmemcpy((char *)&lba, probe + 446 + 8, 4);
        kmemcpy((char *)&nsec, probe + 446 + 12, 4);
        lba &= 0xFFFFFFFFL;
        nsec &= 0xFFFFFFFFL;
        int alone = 1;                  /* entries 2-4 empty: trinix's partition is the only one */
        for (int i = 446 + 16; i < 510; i++) if (probe[i]) alone = 0;
        if (lba % 8 == 0 && lba / 8 > 0 && lba / 8 < ddev_blocks &&
            dev_io(DISK_READ, lba / 8, bb) == 0 && *(long *)bb == 4782969L) {   /* BB_MAGIC */
            dpart = lba / 8;
            if (nsec / 8 > 0 && dpart + nsec / 8 <= ddev_blocks) dblocks = nsec / 8;
            else dblocks = ddev_blocks - dpart;
            /* The disk grew (qm resize, qemu-img resize) and the partition is
             * the only one: it takes the rest of the disk, written back to
             * the MBR as growpart would, and the root file system grows
             * into it when it mounts (fs_grow_root). The image's table
             * named the image's own size, so a larger disk went unused and
             * sysupdate found no room for a second tree. */
            long whole = (ddev_blocks - dpart) * 8;
            if (alone && whole > nsec && whole <= 0xFFFFFFFFL) {
                long n32 = whole;
                kmemcpy(probe + 446 + 12, (char *)&n32, 4);
                if (dev_io(DISK_WRITE, 0, probe) == 0) {
                    kprintf("  disk: partition 1 grew from %ld to %ld blocks\n", nsec / 8, whole / 8);
                    dblocks = whole / 8;
                }
            }
        }
    }
}

static int blk_init(void)
{
    if (vio_find(&dv, 0x1001, 0x1042) < 0) return -1;
    if (vio_begin(&dv, BLK_FLUSH) < 0) return -1;
    if (vio_queue_setup(&dv, &dq, 0) < 0) return -1;
    vio_ready(&dv);
    ddev_blocks = vio_cfg_read(&dv, 0, 8) / 8;   /* the capacity, in sectors */
    if (ddev_blocks <= 0) return -1;
    dkind = 1;
    return 0;
}

/* disk_scsi.c: the virtio-scsi kind, when there is no virtio-blk */
int scsi_init(struct vio *v, struct vioq *q, long *dev_blocks);
long scsi_io(struct vio *v, struct vioq *q, long op, long blk, char *buf);
long scsi_flush(struct vio *v, struct vioq *q);

static int disk_init(void)
{
    if (dkind) return dkind < 0 ? -1 : 0;
    if (blk_init() == 0) { part_probe(); return 0; }
    if (scsi_init(&dv, &dq, &ddev_blocks) == 0 && ddev_blocks > 0) {
        dkind = 2;
        part_probe();
        return 0;
    }
    dkind = -1;
    dblocks = 0;
    return -1;
}

static long dev_io(long op, long blk, char *buf)
{
    return dkind == 2 ? scsi_io(&dv, &dq, op, blk, buf) : blk_io1(op, blk, buf);
}

/* one block of the TFS (the partition on a self-booting disk) */
long x_disk_io(long op, long blk, char *buf)
{
    if (disk_init() < 0 || blk < 0 || blk >= dblocks) return -1;
    return dev_io(op, blk + dpart, buf);
}

long x_disk_blocks(void)
{
    if (dblocks < 0) disk_init();
    return dblocks < 0 ? 0 : dblocks;
}

long x_disk_flush(void)
{
    if (disk_init() < 0) return -1;
    return dkind == 2 ? scsi_flush(&dv, &dq) : blk_flush();
}

#endif
