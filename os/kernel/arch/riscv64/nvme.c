/* nvme.c - an NVMe SSD (the VisionFive 2's M.2 slot, on the JH7110's
 * pcie1) as a raw disk, nvme0n1 (blkdev.c). pci.c's driver table
 * attaches it when a host's scan finds an NVMe controller.
 *
 * The controller is set up the NVMe base specification's way: disable,
 * the admin queues (AQA, ASQ, ACQ), enable, Identify controller and
 * namespace 1, one I/O completion queue and one I/O submission queue.
 * Commands are polled under the kernel lock: a request waits for its
 * completion (phase tag), with a deadline, or is started and waited
 * for later (nvme_start, nvme_finish: readahead in flight while the CPU
 * copies). Whole pages go to the drive as they are (PRPs at them), the
 * rest through a bounce buffer. RAM is identity mapped, so a kernel
 * address is the device's address too. The JH7110's PCIe is coherent
 * with the CPU's caches (StarFive: it enters the U74's front port;
 * Linux does no cache maintenance for it; tested on the board with
 * hot and large files, 2026-12-10), so only a fence orders memory
 * against the doorbells and the completions (sync). Namespaces of 512-byte blocks only: dev.c
 * moves 512-byte sectors. The drive's volatile write cache, when it has
 * one, is flushed (NVMe Flush) by blkdev_flush: after a raw write call,
 * at the root's ordering points (bio.c fs_order).
 */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "board.h"
#include "dma.h"

#define NVME_CLASS 0x010802U            /* mass storage, NVM, NVM Express */

#define REG_CAP   0x00
#define REG_VS    0x08
#define REG_INTMS 0x0c
#define REG_CC    0x14
#define REG_CSTS  0x1c
#define REG_AQA   0x24
#define REG_ASQ   0x28
#define REG_ACQ   0x30
#define REG_DB    0x1000

#define CC_EN       1U
#define CC_IOSQES   (6U << 16)          /* 64-byte submission entries */
#define CC_IOCQES   (4U << 20)          /* 16-byte completion entries */
#define CSTS_RDY    1U
#define CSTS_CFS    2U

#define OP_FLUSH    0x00
#define OP_WRITE    0x01
#define OP_READ     0x02
#define ADM_CREATE_SQ 0x01
#define ADM_CREATE_CQ 0x05
#define ADM_IDENTIFY  0x06

#define QDEPTH  64                      /* entries per queue (a page of submissions) */
#define XFER    64                      /* pages a command moves at most: 256 KiB */

struct sqe { unsigned int cdw0, nsid, rsvd[2]; unsigned long mptr, prp1, prp2; unsigned int cdw10, cdw11, cdw12, cdw13, cdw14, cdw15; };
struct cqe { unsigned int dw0, dw1; unsigned short sqhd, sqid, cid, status; };

static long regs;                       /* BAR0, mapped */
static int dstrd;                       /* doorbell stride: 4 << dstrd bytes */
static struct sqe *asq, *iosq;
static struct cqe *acq, *iocq;
static int asq_tail, acq_head, acq_phase, iosq_tail, iocq_head, iocq_phase;
static unsigned short next_cid;
static unsigned long *prplist;
static unsigned char *bounce, *idbuf;
static long timeout_ms;
static int max_pages, vwc;              /* vwc: a volatile write cache (nvme_flush) */
static int dead;                        /* stopped after a timeout or a fatal status: no more I/O */
static struct blkdev disk;

/* commands started and not yet waited for (nvme_start, nvme_finish):
 * readahead on the drive while the CPU copies what came before */
#define NASYNC 4
static struct pending {
    int used, done, status;
    unsigned short cid;
    int op;
    long npages;
    void *pages[XFER];
    unsigned long *prps;            /* its own PRP list page */
} pend[NASYNC];

static unsigned int rd32(int off) { return rv_mmio_read(regs + off); }
static void wr32(int off, unsigned int v) { rv_mmio_write(regs + off, v); }
static unsigned long rd64(int off) { return rd32(off) | (unsigned long)rd32(off + 4) << 32; }
static void wr64(int off, unsigned long v) { wr32(off, (unsigned int)v); wr32(off + 4, (unsigned int)(v >> 32)); }

/* memory and the device in order: coherent DMA, so no cache maintenance
 * (it took some 1.5 cycles a byte through the L2's Flush64) */
static void sync(void *p, long n) { (void)p; (void)n; rv_io_fence(); }

static int wait_ready(int want)
{
    long end = arch_clock_ms() + timeout_ms;
    for (;;) {
        unsigned int s = rd32(REG_CSTS);
        if (s == 0xffffffffU || (s & CSTS_CFS)) return -EIO;
        if (((s & CSTS_RDY) != 0) == want) return 0;
        if (arch_clock_ms() > end) return -ETIMEDOUT;
    }
}

/* the controller failed (a command timed out, CSTS.CFS, or it reads as
 * all ones): disable it, so it stops working on what was submitted
 * (nothing it still holds may reach the bounce buffer of a later
 * request), and fail all I/O from now on */
static void stop(const char *why)
{
    if (dead) return;
    dead = 1;
    kprintf("nvme0n1: %s; the controller is stopped, the disk fails from now on\n", why);
    wr32(REG_CC, rd32(REG_CC) & ~CC_EN);
    wait_ready(0);
}

/* e onto queue qid (0 admin, 1 I/O), the doorbell rung: its command id */
static unsigned short submit(int qid, struct sqe *e)
{
    struct sqe *q = qid ? iosq : asq;
    int *tail = qid ? &iosq_tail : &asq_tail;
    unsigned short cid = next_cid++;
    e->cdw0 = (e->cdw0 & 0xffffU) | ((unsigned int)cid << 16);
    kmemcpy(&q[*tail], e, sizeof *e);
    sync(&q[*tail], sizeof *e);
    *tail = (*tail + 1) % QDEPTH;
    wr32(REG_DB + (2 * qid) * (4 << dstrd), (unsigned int)*tail);
    return cid;
}

/* the completions queue qid holds now: a started command's goes to its
 * slot; 1 when the one with command id want came (status, dw0 set) */
static int reap(int qid, int want, int *status, unsigned int *dw0)
{
    struct cqe *cq = qid ? iocq : acq;
    int *head = qid ? &iocq_head : &acq_head, *phase = qid ? &iocq_phase : &acq_phase, got = 0;
    for (;;) {
        sync(&cq[*head], sizeof *cq);
        struct cqe c = cq[*head];
        if ((c.status & 1) != *phase) return got;
        if (++*head == QDEPTH) { *head = 0; *phase ^= 1; }
        wr32(REG_DB + (2 * qid + 1) * (4 << dstrd), (unsigned int)*head);
        if (want >= 0 && c.cid == (unsigned short)want) {
            got = 1;
            *status = c.status >> 1;              /* status code and type; 0 success */
            if (dw0) *dw0 = c.dw0;
            continue;
        }
        for (int i = 0; qid && i < NASYNC; i++)
            if (pend[i].used && !pend[i].done && pend[i].cid == c.cid) {
                pend[i].done = 1;
                pend[i].status = c.status >> 1;
            }
    }
}

/* the controller still answers: 0, else stopped and -EIO */
static int alive(long end)
{
    unsigned int s = rd32(REG_CSTS);
    if (s == 0xffffffffU || (s & CSTS_CFS)) { stop(s == 0xffffffffU ? "gone (registers read all ones)" : "fatal status (CSTS.CFS)"); return -EIO; }
    if (arch_clock_ms() > end) { stop("a command timed out"); return -ETIMEDOUT; }
    return 0;
}

/* submit e on queue qid (0 admin, 1 I/O) and poll for its completion:
 * 0, the controller's status (> 0), -ETIMEDOUT or -EIO (stop) */
static int run(int qid, struct sqe *e, unsigned int *dw0)
{
    if (dead) return -EIO;
    unsigned short cid = submit(qid, e);
    long end = arch_clock_ms() + timeout_ms;
    for (;;) {
        int status, r;
        if (reap(qid, cid, &status, dw0)) return status;
        if ((r = alive(end)) < 0) return r;
    }
}

static int identify(unsigned int cns, unsigned int nsid)
{
    struct sqe e;
    kmemset(&e, 0, sizeof e);
    e.cdw0 = ADM_IDENTIFY;
    e.nsid = nsid;
    e.prp1 = (unsigned long)idbuf;
    e.cdw10 = cns;
    sync(idbuf, PAGE);
    int r = run(0, &e, 0);
    sync(idbuf, PAGE);
    return r;
}

/* point the command at the bounce buffer's first n bytes: PRP1 its first
 * page, PRP2 the second page or the list of the pages after the first */
static void prps(struct sqe *e, long n)
{
    int pages = (int)((n + PAGE - 1) / PAGE);
    e->prp1 = (unsigned long)bounce;
    e->prp2 = 0;
    if (pages == 2) e->prp2 = (unsigned long)(bounce + PAGE);
    else if (pages > 2) {
        for (int i = 1; i < pages; i++) prplist[i - 1] = (unsigned long)(bounce + (long)i * PAGE);
        sync(prplist, (pages - 1) * 8);
        e->prp2 = (unsigned long)prplist;
    }
}

/* the drive's volatile write cache onto the medium (blkdev_flush: a raw
 * write's end, the root's fs_order and fsync) */
static long nvme_flush(struct blkdev *b)
{
    (void)b;
    if (!vwc) return 0;
    struct sqe e;
    kmemset(&e, 0, sizeof e);
    e.cdw0 = OP_FLUSH;
    e.nsid = 1;
    int r = run(1, &e, 0);
    if (r) kprintf("nvme0n1: flush: %s %x\n", r < 0 ? "timeout" : "status", r < 0 ? 0 : r);
    return r ? -1 : 0;
}

/* a read or write of npages scattered pages, the PRPs pointing at them
 * (list: the PRP list page when there are more than two); the pages
 * written back and gone from the cache */
static int rw_cmd(struct sqe *e, long op, long sector, long npages, void **pages, unsigned long *list)
{
    long count = npages * (PAGE / 512);
    if (dead || npages < 1 || npages > max_pages || sector < 0 || sector > disk.sectors - count) return -1;
    kmemset(e, 0, sizeof *e);
    e->cdw0 = op == DISK_WRITE ? OP_WRITE : OP_READ;
    e->nsid = 1;
    e->cdw10 = (unsigned int)sector;
    e->cdw11 = (unsigned int)((unsigned long)sector >> 32);
    e->cdw12 = (unsigned int)(count - 1);
    e->prp1 = (unsigned long)pages[0];
    if (npages == 2) e->prp2 = (unsigned long)pages[1];
    else if (npages > 2) {
        for (long i = 1; i < npages; i++) list[i - 1] = (unsigned long)pages[i];
        sync(list, (npages - 1) * 8);
        e->prp2 = (unsigned long)list;
    }
    for (long i = 0; i < npages; i++) sync(pages[i], PAGE);   /* written back; gone from the cache for a read */
    return 0;
}

/* started: the slot (a tag), or -1 when none is free (the caller uses iov) */
static long nvme_start(struct blkdev *b, long op, long sector, long npages, void **pages)
{
    (void)b;
    int i = 0;
    while (i < NASYNC && pend[i].used) i++;
    struct sqe e;
    if (i == NASYNC || !pend[i].prps || rw_cmd(&e, op, sector, npages, pages, pend[i].prps) < 0) return -1;
    struct pending *p = &pend[i];
    p->used = 1;
    p->done = 0;
    p->op = (int)op;
    p->npages = npages;
    for (long k = 0; k < npages; k++) p->pages[k] = pages[k];
    p->cid = submit(1, &e);
    return i;
}

static long nvme_finish(struct blkdev *b, long tag)
{
    (void)b;
    if (tag < 0 || tag >= NASYNC || !pend[tag].used) return -1;
    struct pending *p = &pend[tag];
    long end = arch_clock_ms() + timeout_ms;
    while (!p->done && !dead) {
        int status;
        reap(1, -1, &status, 0);
        if (!p->done && alive(end) < 0) break;
    }
    p->used = 0;
    if (!p->done || p->status) {
        kprintf("nvme0n1: started %s of %ld pages: %s %x\n", p->op == DISK_WRITE ? "write" : "read",
                p->npages, p->done ? "status" : "timeout", p->done ? p->status : 0);
        return -1;
    }
    if (p->op != DISK_WRITE)
        for (long k = 0; k < p->npages; k++) sync(p->pages[k], PAGE);
    return 0;
}

/* one command over scattered pages, the PRPs pointing at them: no copy */
static long nvme_iov(struct blkdev *b, long op, long sector, long npages, void **pages)
{
    (void)b;
    struct sqe e;
    if (rw_cmd(&e, op, sector, npages, pages, prplist) < 0) return -1;
    int r = run(1, &e, 0);
    if (r) {
        kprintf("nvme0n1: %s of %ld pages at %ld: %s %x\n", op == DISK_WRITE ? "write" : "read",
                npages, sector, r < 0 ? "timeout" : "status", r < 0 ? 0 : r);
        return -1;
    }
    if (op != DISK_WRITE)
        for (long i = 0; i < npages; i++) sync(pages[i], PAGE);
    return 0;
}

static long nvme_io(struct blkdev *b, long op, long sector, long count, void *buf)
{
    (void)b;
    if (dead || sector < 0 || count < 1 || count > disk.max || sector > disk.sectors - count) return -1;
    long n = count * 512;
    if ((unsigned long)buf % PAGE == 0 && n % PAGE == 0) {   /* whole pages of contiguous memory: straight at them */
        void *pages[XFER];
        for (long i = 0; i < n / PAGE; i++) pages[i] = (char *)buf + i * PAGE;
        return nvme_iov(b, op, sector, n / PAGE, pages);
    }
    struct sqe e;
    kmemset(&e, 0, sizeof e);
    e.cdw0 = op == DISK_WRITE ? OP_WRITE : OP_READ;
    e.nsid = 1;
    e.cdw10 = (unsigned int)sector;
    e.cdw11 = (unsigned int)((unsigned long)sector >> 32);
    e.cdw12 = (unsigned int)(count - 1);
    prps(&e, n);
    if (op == DISK_WRITE) kmemcpy(bounce, buf, n);
    sync(bounce, n);                    /* written back for a write, gone from the cache for a read */
    int r = run(1, &e, 0);
    if (r) {
        kprintf("nvme0n1: %s of %ld sectors at %ld: %s %x\n", op == DISK_WRITE ? "write" : "read",
                count, sector, r < 0 ? "timeout" : "status", r < 0 ? 0 : r);
        return -1;
    }
    if (op != DISK_WRITE) {
        sync(bounce, n);
        kmemcpy(buf, bounce, n);
    }
    return 0;
}

static void trim(char *dst, unsigned char *src, int n)
{
    int k = 0;
    for (int i = 0; i < n; i++) dst[k++] = src[i] >= 32 && src[i] < 127 ? (char)src[i] : ' ';
    while (k > 0 && dst[k - 1] == ' ') k--;
    dst[k] = 0;
}

static int nvme_setup(long bar)
{
    unsigned long cap = rd64(REG_CAP);
    dstrd = (int)((cap >> 32) & 15);
    timeout_ms = (long)((cap >> 24) & 255) * 500 + 500;
    if (((cap >> 48) & 15) != 0) {      /* MPSMIN above 4 KiB */
        kprintf("nvme: the controller's smallest page is above 4 KiB\n");
        return -ENODEV;
    }
    int mqes = (int)(cap & 0xffff) + 1;
    if (mqes < QDEPTH) {
        kprintf("nvme: queues of %d entries at most\n", mqes);
        return -ENODEV;
    }
    unsigned char *mem = (unsigned char *)frames_alloc(4);   /* asq, acq, iosq, iocq: a page each */
    prplist = (unsigned long *)frames_alloc(1);
    idbuf = (unsigned char *)frames_alloc(1);
    bounce = (unsigned char *)frames_alloc(XFER);
    if (!mem || !prplist || !idbuf || !bounce) return -ENOMEM;
    for (int i = 0; i < NASYNC; i++) pend[i].prps = (unsigned long *)frames_alloc(1);   /* none: no slot */
    kmemset(mem, 0, 4 * PAGE);
    sync(mem, 4 * PAGE);
    asq = (struct sqe *)mem;
    acq = (struct cqe *)(mem + PAGE);
    iosq = (struct sqe *)(mem + 2 * PAGE);
    iocq = (struct cqe *)(mem + 3 * PAGE);

    wr32(REG_CC, rd32(REG_CC) & ~CC_EN);
    if (wait_ready(0) < 0) { kprintf("nvme: does not stop (CSTS %x)\n", (int)rd32(REG_CSTS)); return -EIO; }
    wr32(REG_AQA, (unsigned int)((QDEPTH - 1) << 16 | (QDEPTH - 1)));
    wr64(REG_ASQ, (unsigned long)asq);
    wr64(REG_ACQ, (unsigned long)acq);
    wr32(REG_INTMS, 0xffffffffU);       /* polled: no interrupts */
    asq_tail = acq_head = iosq_tail = iocq_head = 0;
    acq_phase = iocq_phase = 1;
    wr32(REG_CC, CC_IOCQES | CC_IOSQES | CC_EN);   /* NVM command set, 4 KiB pages, round robin */
    if (wait_ready(1) < 0) { kprintf("nvme: does not start (CSTS %x)\n", (int)rd32(REG_CSTS)); return -EIO; }

    if (identify(1, 0)) { kprintf("nvme: Identify controller failed\n"); return -EIO; }
    char model[41], serial[21];
    trim(model, idbuf + 24, 40);
    trim(serial, idbuf + 4, 20);
    int mdts = idbuf[77];
    vwc = idbuf[525] & 1;
    max_pages = XFER;
    if (mdts && mdts < 8 && (1 << mdts) < max_pages) max_pages = 1 << mdts;   /* 2^MDTS pages: past 2^4 the buffer limits */
    if (identify(0, 1)) { kprintf("nvme: Identify namespace 1 failed\n"); return -EIO; }
    unsigned long nsze = 0;
    for (int i = 7; i >= 0; i--) nsze = nsze << 8 | idbuf[i];
    int flbas = idbuf[26] & 15;
    int lbads = idbuf[128 + 4 * flbas + 2];
    if (lbads != 9) {
        kprintf("nvme: namespace 1 has 2^%d-byte blocks; only 512 are read here\n", lbads);
        return -ENODEV;
    }

    struct sqe e;
    kmemset(&e, 0, sizeof e);
    e.cdw0 = ADM_CREATE_CQ;
    e.prp1 = (unsigned long)iocq;
    e.cdw10 = (unsigned int)((QDEPTH - 1) << 16 | 1);
    e.cdw11 = 1;                        /* physically contiguous, no interrupts */
    int r = run(0, &e, 0);
    if (r) { kprintf("nvme: Create I/O completion queue: %x\n", r); return -EIO; }
    kmemset(&e, 0, sizeof e);
    e.cdw0 = ADM_CREATE_SQ;
    e.prp1 = (unsigned long)iosq;
    e.cdw10 = (unsigned int)((QDEPTH - 1) << 16 | 1);
    e.cdw11 = 1U << 16 | 1;             /* completion queue 1, physically contiguous */
    r = run(0, &e, 0);
    if (r) { kprintf("nvme: Create I/O submission queue: %x\n", r); return -EIO; }

    safestrcpy(disk.name, "nvme0n1", sizeof disk.name);
    disk.sectors = (long)nsze;
    disk.max = max_pages * (PAGE / 512);
    disk.io = nvme_io;
    disk.iov = nvme_iov;
    disk.start = nvme_start;
    disk.finish = nvme_finish;
    disk.flush = nvme_flush;
    disk.partitions = 1;
    if (blkdev_register(&disk) < 0) return -ENOSPC;
    unsigned int vs = rd32(REG_VS);
    kprintf("nvme0n1: %s (%s), NVMe %d.%d, %ld MB, /dev/nvme0n1\n", model, serial,
            (int)(vs >> 16), (int)((vs >> 8) & 255), disk.sectors / 2048);
    (void)bar;
    return 0;
}

/* pci.c's driver table: an NVMe controller found on a host's scan */
int rv_nvme_attach(int domain, long bar, long size)
{
    static int units;
    if (units++) {
        kprintf("nvme: one controller is driven; another on pcie%d is left alone\n", domain);
        return 0;
    }
    if (!bar) return -ENODEV;
    regs = rv_pci_mmio_map(bar, size < 0x2000 ? 0x2000 : size);
    if (!regs) return -ENOMEM;
    int r = nvme_setup(bar);
    if (r < 0) {                        /* left disabled; another controller may take the unit */
        wr32(REG_CC, rd32(REG_CC) & ~CC_EN);
        units = 0;
    }
    return r;
}

#endif
