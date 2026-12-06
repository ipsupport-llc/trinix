/* bio.c - block buffer cache. Write-through: bwrite() hits the disk at
 * once, so dependent writes reach it in order (fs_order marks the points);
 * bflush() asks the host to put it on its own disk. */
#include "kernel.h"

static struct buf bufs[NBUF];
static long lru_clock;

/* blocks by number: hash chains, so a hit costs a few probes rather
 * than a pass over every buffer; a miss looks for the least recently
 * used free buffer */
#define NHASH 61
static struct buf *hash[NHASH];

static long hslot(long blockno) { long h = blockno % NHASH; return h < 0 ? h + NHASH : h; }

static void unhash(struct buf *b)
{
    struct buf **pp = &hash[hslot(b->blockno)];
    while (*pp && *pp != b) pp = &(*pp)->hnext;
    if (*pp) *pp = b->hnext;
    b->hnext = 0;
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
            b->ref++;
            b->lru = ++lru_clock;
            return b;
        }
    struct buf *victim = 0;
    for (int i = 0; i < NBUF; i++) {
        struct buf *b = &bufs[i];
        if (b->ref == 0 && (!victim || !b->valid || (victim->valid && b->lru < victim->lru))) victim = b;
        if (victim && !victim->valid) break;
    }
    if (!victim) panic("out of buffers");
    if (victim->valid) unhash(victim);
    victim->blockno = blockno;
    victim->valid = 1;
    victim->ref = 1;
    victim->lru = ++lru_clock;
    victim->hnext = hash[hslot(blockno)];
    hash[hslot(blockno)] = victim;
    disk(DISK_READ, victim);
    return victim;
}

void bwrite(struct buf *b) { disk(DISK_WRITE, b); }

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
    b->ref--;
}
