/* bio.c - block buffer cache. Write-through: bwrite() hits the disk at
 * once, so dependent writes reach it in order (fs_order marks the points);
 * bflush() asks the host to put it on its own disk. */
#include "kernel.h"

/* The buffers: as many as RAM allows (a sixteenth of the frames, 48 at
 * least, NBUF_MAX at most), each block in a frame of its own, taken at
 * boot (binit). Free buffers (ref 0) are on a list, least recently used
 * first, so a miss takes the head in constant time; blocks are found
 * through hash chains, one chain per two buffers or so. */
#define NBUF_MIN 48
#define NBUF_MAX 65536
static struct buf *bufs, **hash, freelist;
long nbuf;
static long nhash;
long bio_hits, bio_misses, bio_writes;   /* /proc/meminfo */

static long hslot(int dev, long blockno) { long h = (blockno * NMOUNT + dev) % nhash; return h < 0 ? h + nhash : h; }

static void unhash(struct buf *b)
{
    struct buf **pp = &hash[hslot(b->dev, b->blockno)];
    while (*pp && *pp != b) pp = &(*pp)->hnext;
    if (*pp) *pp = b->hnext;
    b->hnext = 0;
}

static void list_remove(struct buf *b)
{
    b->prev->next = b->next;
    b->next->prev = b->prev;
    b->prev = b->next = 0;
}

static void list_tail(struct buf *b)       /* the most recently used end */
{
    b->prev = freelist.prev;
    b->next = &freelist;
    freelist.prev->next = b;
    freelist.prev = b;
}

static char *boot_frames(long bytes)
{
    char *p = frames_alloc((int)((bytes + PAGE - 1) / PAGE));
    if (!p) panic("bio: no memory for the buffer cache");
    return p;
}

void binit(void)
{
    /* a sixteenth of what is free once the kernel is up, never past half
     * of it, and smaller when frames run out: the cache must not starve
     * the system it serves */
    long free = frames_free();
    nbuf = free / 16;
    if (nbuf < NBUF_MIN) nbuf = NBUF_MIN;
    if (nbuf > NBUF_MAX) nbuf = NBUF_MAX;
    if (nbuf > free / 2) nbuf = free / 2 > NBUF_MIN / 2 ? free / 2 : NBUF_MIN / 2;
    nhash = nbuf / 2 + 1;
    bufs = (struct buf *)boot_frames(nbuf * (long)sizeof(struct buf));
    hash = (struct buf **)boot_frames(nhash * (long)sizeof(struct buf *));
    freelist.prev = freelist.next = &freelist;
    long made = 0;
    for (long i = 0; i < nbuf; i++) {
        long f = frame_alloc_raw();
        if (!f) break;
        bufs[i].data = (long *)P2V(f * PAGE);
        list_tail(&bufs[i]);
        made++;
    }
    if (made < 8) panic("bio: no memory for the buffer cache");
    nbuf = made;
}

long getword(char *p)
{
#ifdef __riscv
    if ((long)p % WORD) {
        long v;
        kmemcpy(&v, p, WORD);
        return v;
    }
#endif
    return *(long *)p;
}

void putword(char *p, long v)
{
#ifdef __riscv
    if ((long)p % WORD) { kmemcpy(p, &v, WORD); return; }
#endif
    *(long *)p = v;
}

/* A mounted file system's block on its disk: BSIZE / 512 sectors */
static long mounted_io(struct mount *m, long op, long blockno, void *data)
{
    long per = BSIZE / 512;
    if (m->failed || !m->disk || blockno < 0 || blockno >= m->disk->sectors / per) return -1;
    return m->disk->io(m->disk, op, blockno * per, per, data);
}

static void disk(long op, struct buf *b)
{
    /* The caller's reference pins b through completion. On SD the
     * suspended filesystem operation also keeps other callers out of
     * the cache, including hash hits on a read that is still filling b. */
    if (b->dev) {                       /* another disk: its failure fails it, not the machine */
        struct mount *m = &mounts[b->dev];
        if (op == DISK_WRITE) m->dirty = 1;
        if (mounted_io(m, op, b->blockno, b->data) == 0) return;
        if (!m->failed) kprintf("disk error on %s block %ld: %s is read-only from now on, reads give zeros\n",
                                m->disk ? m->disk->name : "(gone)", b->blockno, m->on);
        m->failed = m->ro = 1;
        if (op == DISK_READ) kmemset((char *)b->data, 0, BSIZE);
        return;
    }
    if (arch_disk_io(op, b->blockno, b->data) != 0) {
        kprintf("disk error on block %ld\n", b->blockno);
        panic("disk");
    }
}

static void run_end_of(struct buf *b);

struct buf *bread(long blockno) { return bread_dev(0, blockno); }

/* forget an unmounted file system's buffers (none is in use: fs_unmount checked) */
static void runs_end(int dev);

void binval(int dev)
{
    runs_end(dev);
    for (long i = 0; i < nbuf; i++)
        if (bufs[i].valid && bufs[i].dev == dev) { unhash(&bufs[i]); bufs[i].valid = 0; }
}

struct buf *bread_dev(int dev, long blockno)
{
    BKL_HELD("bread");
again:
    for (struct buf *b = hash[hslot(dev, blockno)]; b; b = b->hnext)
        if (b->blockno == blockno && b->dev == dev) {
            if (b->io) { run_end_of(b); goto again; }   /* read ahead: wait for it (a failed one is gone) */
            if (b->ref++ == 0) list_remove(b);
            bio_hits++;
            return b;
        }
    struct buf *victim = freelist.next;
    if (victim == &freelist) panic("out of buffers");
    list_remove(victim);
    if (victim->valid) unhash(victim);
    victim->blockno = blockno;
    victim->dev = dev;
    victim->valid = 1;
    victim->ref = 1;
    victim->hnext = hash[hslot(dev, blockno)];
    hash[hslot(dev, blockno)] = victim;
    bio_misses++;
    disk(DISK_READ, victim);
    return victim;
}

void bwrite(struct buf *b) { bio_writes++; disk(DISK_WRITE, b); }

/* ---- runs: consecutive blocks in one disk request ---- */
#define RUN_MAX 64

/* how many pages one request of dev's disk takes (0: no runs there) */
static long run_pages(int dev)
{
    if (!dev) return arch_disk_iov_max();
    struct mount *m = &mounts[dev];
    if (m->failed || !m->disk || !m->disk->iov) return 0;
    long n = m->disk->max / (BSIZE / 512);
    return n > RUN_MAX ? RUN_MAX : n;
}

/* bs[0..n), blocks blockno.. of dev, in one request; 0, else -1 */
static long disk_run(int dev, long op, long blockno, long n, struct buf **bs)
{
    void *pages[RUN_MAX];
    for (long i = 0; i < n; i++) pages[i] = bs[i]->data;
    if (!dev) return arch_disk_iov(op, blockno, n, pages);
    struct mount *m = &mounts[dev];
    if (blockno < 0 || blockno + n > m->disk->sectors / (BSIZE / 512)) return -1;
    if (op == DISK_WRITE) m->dirty = 1;
    return m->disk->iov(m->disk, op, blockno * (BSIZE / 512), n, pages);
}

/* n buffers of consecutive blocks of one file system, written in as
 * few requests as its disk takes; where it takes no runs, or a run
 * fails, one at a time (with disk()'s handling of an error) */
void bwrite_run(struct buf **bs, long n)
{
    bio_writes += n;
    long max = run_pages(bs[0]->dev);
    for (long i = 0; i < n; ) {
        long k = 1;
        while (max > 1 && i + k < n && k < max && bs[i + k]->dev == bs[i]->dev &&
               bs[i + k]->blockno == bs[i]->blockno + k) k++;
        if (k == 1 || disk_run(bs[i]->dev, DISK_WRITE, bs[i]->blockno, k, bs + i) != 0)
            for (long j = 0; j < k; j++) disk(DISK_WRITE, bs[i + j]);
        i += k;
    }
}

/* ---- reads ahead in flight: a run started on a disk that can (NVMe),
 * its buffers held (ref) and marked (io) until a bread or bnew of one
 * of them, binval, or the slot's reuse waits for it ---- */
#define NRUN 4
static struct run {
    int used, dev;
    long tag, n, age;
    struct buf *bs[RUN_MAX];
} runs[NRUN];
static long run_age;

static long disk_start(int dev, long op, long blockno, long n, struct buf **bs)
{
    void *pages[RUN_MAX];
    for (long i = 0; i < n; i++) pages[i] = bs[i]->data;
    if (!dev) return arch_disk_start(op, blockno, n, pages);
    struct mount *m = &mounts[dev];
    if (m->failed || !m->disk || !m->disk->start || blockno < 0 || blockno + n > m->disk->sectors / (BSIZE / 512)) return -1;
    return m->disk->start(m->disk, op, blockno * (BSIZE / 512), n, pages);
}

static void run_end(struct run *r)
{
    long rc = !r->dev ? arch_disk_finish(r->tag) :
              mounts[r->dev].disk && mounts[r->dev].disk->finish ? mounts[r->dev].disk->finish(mounts[r->dev].disk, r->tag) : -1;
    r->used = 0;
    for (long j = 0; j < r->n; j++) {
        struct buf *b = r->bs[j];
        b->io = 0;
        if (rc != 0) { unhash(b); b->valid = 0; }   /* bread reads it alone, an error reported as ever */
        brelse(b);
    }
}

static void run_end_of(struct buf *b) { run_end(&runs[b->io - 1]); }

static void runs_end(int dev)
{
    for (int i = 0; i < NRUN; i++)
        if (runs[i].used && (dev < 0 || runs[i].dev == dev)) run_end(&runs[i]);
}

/* a free run slot, the oldest run waited for when there is none */
static struct run *run_slot(void)
{
    struct run *old = &runs[0];
    for (int i = 0; i < NRUN; i++) {
        if (!runs[i].used) return &runs[i];
        if (runs[i].age < old->age) old = &runs[i];
    }
    run_end(old);
    return old;
}

/* blocks[0..n) of dev into the cache ahead of their reads: those not
 * there yet, a run of consecutive ones a request, started without
 * waiting where the disk can (the run is waited for when a block of it
 * is wanted). Nothing on a disk that takes no runs; a run that fails is
 * dropped (bread reads its blocks one at a time then, and reports an
 * error as ever). */
void bprefetch(int dev, long *blocks, long n)
{
    long max = run_pages(dev);
    if (max < 2) return;
    struct buf *bs[RUN_MAX];
    for (long i = 0; i < n; ) {
        long k = 0;
        while (i + k < n && k < max && blocks[i + k] && (k == 0 || blocks[i + k] == blocks[i] + k)) {
            struct buf *h = 0;
            for (struct buf *b = hash[hslot(dev, blocks[i + k])]; b && !h; b = b->hnext)
                if (b->blockno == blocks[i + k] && b->dev == dev) h = b;
            if (h) break;                           /* cached: the run ends before it */
            k++;
        }
        if (k < 2) { i += k ? k : 1; continue; }
        struct run *r = run_slot();
        for (long j = 0; j < k; j++) bs[j] = bnew_dev(dev, blocks[i] + j);
        bio_misses += k;
        /* held buffers in flight: only where the cache has room for them */
        long tag = nbuf >= 4 * NRUN * RUN_MAX ? disk_start(dev, DISK_READ, blocks[i], k, bs) : -1;
        if (tag >= 0) {
            r->used = 1;
            r->dev = dev;
            r->tag = tag;
            r->n = k;
            r->age = run_age++;
            for (long j = 0; j < k; j++) { r->bs[j] = bs[j]; bs[j]->io = (int)(r - runs) + 1; }
            i += k;
            continue;
        }
        int ok = disk_run(dev, DISK_READ, blocks[i], k, bs) == 0;
        for (long j = 0; j < k; j++) {
            if (!ok) { unhash(bs[j]); bs[j]->valid = 0; }
            brelse(bs[j]);
        }
        i += k;
    }
}

/* the buffer for a block its caller will fill whole: no read (a new
 * data block a write covers); a cached one is handed back as it is */
struct buf *bnew_dev(int dev, long blockno)
{
    BKL_HELD("bnew");
again:
    for (struct buf *b = hash[hslot(dev, blockno)]; b; b = b->hnext)
        if (b->blockno == blockno && b->dev == dev) {
            if (b->io) { run_end_of(b); goto again; }
            if (b->ref++ == 0) list_remove(b);
            return b;
        }
    struct buf *victim = freelist.next;
    if (victim == &freelist) panic("out of buffers");
    list_remove(victim);
    if (victim->valid) unhash(victim);
    victim->blockno = blockno;
    victim->dev = dev;
    victim->valid = 1;
    victim->ref = 1;
    victim->hnext = hash[hslot(dev, blockno)];
    hash[hslot(dev, blockno)] = victim;
    return victim;
}

/* sync and fsync (docs/OS.md "sync"): every write is with the emulator
 * already, which hands it to the image file; the disk's flush makes the
 * host write the image to its own disk. An emulator older than the
 * command refuses it (status -1): fs_init asks once, and without it a
 * flush is done at once. A flush the host could not make (-2) shows
 * that the command is there: such a failure at boot disables nothing */
static int can_flush;

void bflush_init(void) { can_flush = arch_disk_flush() != -1; }

/* the root's disk, then every mounted disk written since its last flush */
long bflush(void)
{
    long r = 0;
    for (int d = 1; d < NMOUNT; d++)
        if (mounts[d].used && mounts[d].dirty && !mounts[d].failed) {
            mounts[d].dirty = 0;
            if (blkdev_flush(mounts[d].disk) != 0) r = -EIO;
        }
    if (!can_flush) return r;
    return arch_disk_flush() == 0 ? r : -EIO;
}

/* An ordering point between dependent metadata writes. They already
 * reach the disk in program order: bwrite() is write-through, and the
 * emulator hands each sector to the host OS at once, so a guest power
 * loss or a killed emulator keeps the order. Only a crash of the host
 * itself could reorder them, and asking it to sync here (F_FULLFSYNC on
 * macOS) at every directory change doubled the os suite's time; the
 * host sync stays at sync(2), unmount and halt (bflush). */
void fs_order(void)
{
}

void brelse(struct buf *b)
{
    if (b->ref <= 0) panic("brelse");
    if (--b->ref == 0) list_tail(b);
}
