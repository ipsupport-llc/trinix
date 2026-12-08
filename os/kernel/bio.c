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

static long hslot(long blockno) { long h = blockno % nhash; return h < 0 ? h + nhash : h; }

static void unhash(struct buf *b)
{
    struct buf **pp = &hash[hslot(b->blockno)];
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

static void disk(long op, struct buf *b)
{
    /* The caller's reference pins b through completion. On SD the
     * suspended filesystem operation also keeps other callers out of
     * the cache, including hash hits on a read that is still filling b. */
    if (arch_disk_io(op, b->blockno, b->data) != 0) {
        kprintf("disk error on block %ld\n", b->blockno);
        panic("disk");
    }
}

struct buf *bread(long blockno)
{
    BKL_HELD("bread");
    for (struct buf *b = hash[hslot(blockno)]; b; b = b->hnext)
        if (b->blockno == blockno) {
            if (b->ref++ == 0) list_remove(b);
            bio_hits++;
            return b;
        }
    struct buf *victim = freelist.next;
    if (victim == &freelist) panic("out of buffers");
    list_remove(victim);
    if (victim->valid) unhash(victim);
    victim->blockno = blockno;
    victim->valid = 1;
    victim->ref = 1;
    victim->hnext = hash[hslot(blockno)];
    hash[hslot(blockno)] = victim;
    bio_misses++;
    disk(DISK_READ, victim);
    return victim;
}

void bwrite(struct buf *b) { bio_writes++; disk(DISK_WRITE, b); }

/* sync and fsync (docs/OS.md "sync"): every write is with the emulator
 * already, which hands it to the image file; the disk's flush makes the
 * host write the image to its own disk. An emulator older than the
 * command refuses it (status -1): fs_init asks once, and without it a
 * flush is done at once. A flush the host could not make (-2) shows
 * that the command is there: such a failure at boot disables nothing */
static int can_flush;

void bflush_init(void) { can_flush = arch_disk_flush() != -1; }

long bflush(void)
{
    if (!can_flush) return 0;
    return arch_disk_flush() == 0 ? 0 : -EIO;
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
