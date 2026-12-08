/* disk_scsi.c - a disk on a virtio-scsi controller (disk.c's
 * second kind): one target (0), LUN 0, on the request queue (2),
 * with READ(10), WRITE(10), READ CAPACITY(10), TEST UNIT READY,
 * SYNCHRONIZE CACHE(10) for a flush and REQUEST SENSE after a
 * check condition. Proxmox's default controller is "VirtIO SCSI
 * single" (virtio-scsi-pci); QEMU's scsi-hd behind it reports
 * 512-byte sectors, so one 4096-byte block is eight sectors -
 * the driver takes the sector size from READ CAPACITY and
 * refuses one that does not divide a block.
 *
 * One command at a time, polled, under the big kernel lock (as
 * disk.c's virtio-blk): the request header and any write data
 * out, the response header and any read data in. */
#include "../../kernel.h"

#ifdef __x86_64__
#include "virtio.h"

#define CDB_SIZE 32
#define SENSE_SIZE 96
#define REQ_LEN (8 + 8 + 3 + CDB_SIZE)          /* lun, id, attrs, cdb */
#define RESP_LEN (4 + 4 + 2 + 1 + 1 + SENSE_SIZE)

static unsigned char sreq[REQ_LEN];
static unsigned char sresp[RESP_LEN];
static unsigned char ssense[SENSE_SIZE];
static long ssec = 512;                         /* the sector size */
static long snext_id = 1;

static long be32(unsigned char *p) { return ((long)p[0] << 24) + (p[1] << 16) + (p[2] << 8) + p[3]; }
static void putbe32(unsigned char *p, long v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void putbe16(unsigned char *p, long v) { p[0] = v >> 8; p[1] = v; }

/* one command: cdb of cdblen, data either out (wr) or in, dlen
 * bytes at buf (0: none). 0 = GOOD; -1 = it failed (the sense is
 * in ssense after a check condition, fetched here) */
static long scsi_cmd(struct vio *v, struct vioq *q, unsigned char *cdb, long cdblen,
                     char *buf, long dlen, int wr)
{
    kmemset((char *)sreq, 0, sizeof sreq);
    kmemset((char *)sresp, 0, sizeof sresp);
    sreq[0] = 1;                                /* the LUN: target 0, LUN 0 */
    sreq[1] = 0;
    sreq[2] = 0x40;
    long id = snext_id++;
    kmemcpy((char *)sreq + 8, (char *)&id, 8);
    /* task_attr 0 (simple), prio 0, crn 0 stay zero */
    for (long i = 0; i < cdblen && i < CDB_SIZE; i++) sreq[19 + i] = cdb[i];
    int n = 0;
    q->desc[n].addr = V2P((char *)sreq);
    q->desc[n].len = REQ_LEN;
    q->desc[n].flags = VD_NEXT;
    q->desc[n].next = n + 1;
    n++;
    if (dlen && wr) {
        q->desc[n].addr = V2P(buf);
        q->desc[n].len = (unsigned int)dlen;
        q->desc[n].flags = VD_NEXT;
        q->desc[n].next = n + 1;
        n++;
    }
    int respd = n;
    q->desc[n].addr = V2P((char *)sresp);
    q->desc[n].len = RESP_LEN;
    q->desc[n].flags = VD_WRITE + (dlen && !wr ? VD_NEXT : 0);
    q->desc[n].next = n + 1;
    n++;
    if (dlen && !wr) {
        q->desc[n].addr = V2P(buf);
        q->desc[n].len = (unsigned int)dlen;
        q->desc[n].flags = VD_WRITE;
        q->desc[n].next = 0;
        n++;
    }
    (void)respd;
    q->avail[2 + q->avail[1] % q->qsz] = 0;
    q->avail[1]++;
    vio_notify(v, q);
    long t0 = arch_clock_ms();
    while (q->usedf[1] == q->last_used)
        if (arch_clock_ms() - t0 > 10000) return -1;
    q->last_used++;
    vio_ack(v);
    if (sresp[11] != 0) return -1;              /* the response: not completed */
    if (sresp[10] == 0) return 0;               /* GOOD */
    if (sresp[10] == 2) {                       /* CHECK CONDITION: the sense */
        long n32;                               /* sense_len, little-endian */
        kmemcpy((char *)&n32, (char *)sresp, 4);
        n32 &= 0xFFFFFFFFL;
        if (n32 > SENSE_SIZE) n32 = SENSE_SIZE;
        kmemcpy((char *)ssense, (char *)sresp + 12, n32);
        /* ask again the explicit way when the autosense is empty */
        if (n32 == 0) {
            unsigned char c[6] = { 0x03, 0, 0, 0, SENSE_SIZE, 0 };
            /* one level only: a failed REQUEST SENSE ends it */
            static int in_sense;
            if (!in_sense) {
                in_sense = 1;
                scsi_cmd(v, q, c, 6, (char *)ssense, SENSE_SIZE, 0);
                in_sense = 0;
            }
        }
    }
    return -1;
}

int scsi_init(struct vio *v, struct vioq *q, long *dev_blocks)
{
    if (vio_find(v, 0x1004, 0x1048) < 0) return -1;
    if (vio_begin(v, 0) < 0) return -1;
    if (vio_queue_setup(v, q, 2) < 0) return -1;    /* the request queue */
    vio_ready(v);
    unsigned char tur[6] = { 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 10; i++)                    /* bounded: it may wake up */
        if (scsi_cmd(v, q, tur, 6, 0, 0, 0) == 0) break;
        else if (i == 9) return -1;
    static unsigned char cap[8];
    unsigned char rc[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (scsi_cmd(v, q, rc, 10, (char *)cap, 8, 0) < 0) return -1;
    long last = be32(cap), sz = be32(cap + 4);
    if (sz <= 0 || 4096 % sz || last < 0) return -1;
    /* READ CAPACITY(10) saturates at 0xFFFFFFFF: a bigger disk
     * would need the 16-byte form; refuse rather than truncate */
    if (last == 0xFFFFFFFFL) return -1;
    ssec = sz;
    *dev_blocks = (last + 1) / (4096 / ssec);
    return *dev_blocks > 0 ? 0 : -1;
}

long scsi_io(struct vio *v, struct vioq *q, long op, long blk, char *buf)
{
    int wr = op == DISK_WRITE;
    unsigned char c[10];
    kmemset((char *)c, 0, sizeof c);
    c[0] = wr ? 0x2A : 0x28;
    putbe32(c + 2, blk * (4096 / ssec));
    putbe16(c + 7, 4096 / ssec);
    return scsi_cmd(v, q, c, 10, buf, 4096, wr);
}

long scsi_flush(struct vio *v, struct vioq *q)
{
    unsigned char c[10];
    kmemset((char *)c, 0, sizeof c);
    c[0] = 0x35;                                /* SYNCHRONIZE CACHE(10), all */
    return scsi_cmd(v, q, c, 10, 0, 0, 0);
}

#endif
