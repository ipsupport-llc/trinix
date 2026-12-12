/* fs.c - TFS: block allocation, inodes, file data, directories, paths.
 * On-disk layout: docs/OS.md. Everything is write-through (bio.c). */
#include "kernel.h"
#include <sys/boot.h>

static struct ktab icache = { sizeof(struct inode), 3 };   /* in-core inodes; grows (ktab.c) */

/* the root is mounted read-only at boot; init checks it (fsck) when it
 * was not cleanly unmounted and remounts it read-write. Word 8 of the
 * superblock is 1 when the file system is clean: remounting it
 * read-write clears it, a read-only remount, an unmount or a shutdown
 * sets it. The same holds for each mounted file system. */
struct mount mounts[NMOUNT] = { { 1, 1 } };      /* the root: used, read-only */
#define SB(dev) (mounts[dev].sb)

void fs_setstate_dev(int dev, int clean)
{
    if (mounts[dev].failed) return;
    if (clean) fs_order();
    struct buf *b = bread_dev(dev, mounts[dev].sbno);
    b->data[SB_STATE] = clean;
    bwrite(b);
    brelse(b);
    fs_order();
    if (clean && dev) blkdev_flush(mounts[dev].disk);   /* a mounted disk's cache (the root's: at halt or sync) */
}

void fs_setstate(int clean) { fs_setstate_dev(0, clean); }

/* a disk file whose change its read-only file system forbids */
int fs_ro_inode(struct inode *ip)
{
    return mounts[ip->dev].ro && ip->inum < PROC_INO && ip->type != T_DEV && ip->type != T_FIFO;
}

/* the base tree under /usr (docs/OS.md "The base: trees A and B"):
 * /system/A or /system/B, the one the boot block binds to the slot
 * this kernel booted from (the active slot when it was loaded
 * directly); 0 on a disk without /system, where /usr is itself */
static long tree_ino, tree_of;

void fs_init(void)
{
    binit();
    bflush_init();                     /* does the disk take the flush command (bio.c) */
    struct buf *b = bread(0);
    long *boot = b->data;
    if (boot[0] != BOOT_MAGIC) panic("no boot block");
    mounts[0].sbno = boot[BOOT_SUPER];
    if (boot[BB_VER] == BB_VERSION) {
        bootinfo_match_external_slot(boot);
        long s = bootinfo_slotnum();
        tree_of = boot[BB_TREE + (s >= 0 ? s : boot[BB_ACTIVE] == 1)] == 1;
    }
    brelse(b);
    b = bread(mounts[0].sbno);
    kmemcpy((char *)&SB(0), (char *)b->data, sizeof SB(0));
    fs_was_clean = b->data[SB_STATE] == 1;
    brelse(b);
    if (SB(0).magic != FS_MAGIC) panic("bad superblock");
    safestrcpy(mounts[0].on, "/", sizeof mounts[0].on);
    if (fs_was_clean) fs_grow_root(mounts[0].sbno, arch_disk_blocks());
    kprintf("  root fs: %ld blocks, %ld inodes, %s, mounted read-only\n", SB(0).nblocks, SB(0).ninodes,
            fs_was_clean ? "clean" : "NOT CLEAN (needs fsck)");
    struct inode *root = iget(ROOTINO), *sys = dirlookup(root, "system", 0), *t = 0;
    if (sys) t = dirlookup(sys, tree_of ? "B" : "A", 0);
    if (t && t->type == T_DIR) {
        tree_ino = t->inum;
        kprintf("  base: tree %c (/system/%c) under /usr\n", (int)('A' + tree_of), (int)('A' + tree_of));
    }
    if (t) iput(t);
    if (sys) iput(sys);
    iput(root);
}

long fs_tree(void) { return tree_ino ? tree_of : -1; }

/* ---- blocks ---- */

/* The search for a free block starts where the last one ended (a
 * rotor), not at block 0: scanning the whole bitmap for every block
 * written was a third of the kernel's time. bfree moves the rotor back,
 * so freed blocks are still found first. */
static long balloc(int dev, int metadata)
{
    struct mount *m = &mounts[dev];
    long start = m->brotor >= m->sb.datastart && m->brotor < m->sb.nblocks ? m->brotor : m->sb.datastart;
    for (int pass = 0; pass < 2; pass++) {
        long blk = pass ? m->sb.datastart : start, to = pass ? start : m->sb.nblocks;
        while (blk < to) {
            long bb = blk / BSIZE, end = (bb + 1) * BSIZE;
            struct buf *b = bread_dev(dev, m->sb.bmapstart + bb);
            char *map = (char *)b->data;
            if (end > to) end = to;
            for (; blk < end; blk++) {
                if (map[blk % BSIZE] != 0) continue;
                map[blk % BSIZE] = 1;
                bwrite(b);
                brelse(b);
                m->brotor = blk + 1;
                struct buf *z = bread_dev(dev, blk);
                kmemset((char *)z->data, 0, BSIZE);
                bwrite(z);
                brelse(z);
                if (metadata) fs_order();  /* a new directory block or indirect table contains zeros */
                return blk;
            }
            brelse(b);
        }
    }
    return 0;
}

/* up to want consecutive free data blocks from the rotor on, within one
 * bitmap block: marked in one bitmap write, not zeroed (the caller
 * writes each whole before a pointer reaches it). How many, 0 when the
 * disk is full; *first the first. */
static long balloc_run(int dev, long want, long *first)
{
    struct mount *m = &mounts[dev];
    long start = m->brotor >= m->sb.datastart && m->brotor < m->sb.nblocks ? m->brotor : m->sb.datastart;
    for (int pass = 0; pass < 2; pass++) {
        long blk = pass ? m->sb.datastart : start, to = pass ? start : m->sb.nblocks;
        while (blk < to) {
            long bb = blk / BSIZE, end = (bb + 1) * BSIZE;
            struct buf *b = bread_dev(dev, m->sb.bmapstart + bb);
            char *map = (char *)b->data;
            if (end > to) end = to;
            for (; blk < end; blk++) {
                if (map[blk % BSIZE] != 0) continue;
                long k = 0;
                while (k < want && blk + k < end && map[(blk + k) % BSIZE] == 0) map[(blk + k++) % BSIZE] = 1;
                bwrite(b);
                brelse(b);
                m->brotor = blk + k;
                *first = blk;
                return k;
            }
            brelse(b);
        }
    }
    return 0;
}

static struct dinode *dino(struct buf *b, long inum);

/* free data blocks and inodes (statfs, /proc/sys/fs) */
long fs_free_blocks(int dev)
{
    long n = 0;
    for (long bb = 0; bb < SB(dev).nbmap; bb++) {
        struct buf *b = bread_dev(dev, SB(dev).bmapstart + bb);
        char *map = (char *)b->data;
        for (long i = 0; i < BSIZE; i++) {
            long blk = bb * BSIZE + i;
            if (blk >= SB(dev).nblocks) break;
            if (blk >= SB(dev).datastart && map[i] == 0) n++;
        }
        brelse(b);
    }
    return n;
}

long fs_free_inodes(int dev)
{
    long n = 0;
    for (long bi = 0; bi * IPB < SB(dev).ninodes; bi++) {
        struct buf *b = bread_dev(dev, SB(dev).inodestart + bi);
        for (long j = 0; j < IPB; j++) {
            long inum = bi * IPB + j;
            if (inum >= 1 && inum < SB(dev).ninodes && dino(b, inum)->type == 0) n++;
        }
        brelse(b);
    }
    return n;
}

/* A truncation frees blocks in a batch: the bitmap block they are in
 * is held and written once, when the frees move to another bitmap block
 * and at the end (it was a write each, 32768 of them for a 128 MiB
 * file). The pointers were cut and written before, so a crash still
 * only leaks space. */
static struct buf *fbatch;
static int fbatch_on;

static void bfree_batch(void) { fbatch_on = 1; }

static void bfree_flush(void)
{
    if (fbatch) { bwrite(fbatch); brelse(fbatch); fbatch = 0; }
    fbatch_on = 0;
}

static void bfree(int dev, long blk)
{
    if (fbatch_on) {
        long bb = SB(dev).bmapstart + blk / BSIZE;
        if (fbatch && (fbatch->dev != dev || fbatch->blockno != bb)) { bwrite(fbatch); brelse(fbatch); fbatch = 0; }
        if (!fbatch) fbatch = bread_dev(dev, bb);
        ((char *)fbatch->data)[blk % BSIZE] = 0;
        if (blk < mounts[dev].brotor) mounts[dev].brotor = blk;
        return;
    }
    struct buf *b = bread_dev(dev, SB(dev).bmapstart + blk / BSIZE);
    ((char *)b->data)[blk % BSIZE] = 0;
    bwrite(b);
    brelse(b);
    if (blk < mounts[dev].brotor) mounts[dev].brotor = blk;
}

/* ---- inodes ---- */

static struct dinode *dino(struct buf *b, long inum)
{
    return (struct dinode *)((char *)b->data + (inum % IPB) * (DINODE_WORDS * WORD));
}

void iupdate(struct inode *ip)
{
    if (devfs_node(ip)) { devfs_save(ip); return; }
    if (ip->inum >= PROC_INO) return;
    struct buf *b = bread_dev(ip->dev, SB(ip->dev).inodestart + ip->inum / IPB);
    struct dinode *d = dino(b, ip->inum);
    d->type = ip->type;
    d->nlink = ip->nlink;
    d->size = ip->size;
    d->rdev = ip->major * 81 + ip->minor;
    for (int i = 0; i < NDIRECT + NLEVELS; i++) d->addrs[i] = ip->addrs[i];
    d->mode = ip->mode;
    d->uid = ip->uid;
    d->gid = ip->gid;
    d->mtime = ip->mtime;
    bwrite(b);
    brelse(b);
}

struct inode *iget(long inum) { return iget_dev(0, inum); }

struct inode *iget_dev(int dev, long inum)
{
    BKL_HELD("iget");
    struct inode *empty = 0;
    for (long c = 0; c < icache.n; c++)
        for (long k = 0; k < icache.per; k++) {
            struct inode *ip = (struct inode *)icache.dir[c] + k;
            if (ip->ref > 0 && ip->inum == inum && ip->dev == dev) { ip->ref++; return ip; }
            if (!empty && ip->ref == 0) empty = ip;
        }
    if (!empty) {
        if (ktab_grow(&icache) < 0) panic("inode cache: out of memory");
        empty = (struct inode *)ktab_entry(&icache, icache.n - 1, 0);
    }
    struct inode *ip = empty;
    ip->inum = inum;
    ip->dev = dev;
    ip->ref = 1;
    ip->fifo = 0;
    ip->ra = ip->ra_end = 0;
    if (inum >= PROC_INO) { proc_fill(ip); return ip; }
    struct buf *b = bread_dev(dev, SB(dev).inodestart + inum / IPB);
    struct dinode *d = dino(b, inum);
    ip->type = d->type;
    ip->nlink = d->nlink;
    ip->size = d->size;
    ip->major = d->rdev / 81;
    ip->minor = d->rdev % 81;
    for (int i = 0; i < NDIRECT + NLEVELS; i++) ip->addrs[i] = d->addrs[i];
    ip->mode = d->mode;
    ip->uid = d->uid;
    ip->gid = d->gid;
    ip->mtime = d->mtime;
    brelse(b);
    ip->valid = 1;
    return ip;
}

struct inode *idup(struct inode *ip) { if (ip) ip->ref++; return ip; }

/* ---- block trees ----
 * A file's block n is direct (n < NDIRECT) or under one of the indirect
 * pointers: level 1 covers NINDIRECT blocks, level 2 NINDIRECT^2,
 * level 3 NINDIRECT^3.
 * One walk serves all three, for finding, freeing and cutting. */

static long span(int level)                      /* file blocks under a pointer */
{
    long s = 1;
    while (level-- > 0) s *= NINDIRECT;
    return s;
}

static long bmap(struct inode *ip, long n, int alloc);

#define MAXFILEBLOCKS (NDIRECT + NINDIRECT + NINDIRECT * NINDIRECT + NINDIRECT * NINDIRECT * NINDIRECT)

/* free the tree at b (level 0: a data block) */
static void free_tree(int dev, long b, int level)
{
    if (level > 0) {
        struct buf *t = bread_dev(dev, b);
        for (int i = 0; i < NINDIRECT; i++) if (t->data[i]) free_tree(dev, t->data[i], level - 1);
        brelse(t);
    }
    bfree(dev, b);
}

/* Detach whole subtrees before freeing any of their blocks. A crash
 * between the pointer write and the bitmap write can only leak space. */
static void cut_tree(int dev, long b, int level, long keep)
{
    long step = span(level - 1);
    long first = (keep + step - 1) / step;
    struct buf *t = bread_dev(dev, b);
    long removed[NINDIRECT];
    int dirty = 0;
    for (long i = first; i < NINDIRECT; i++) {
        removed[i] = t->data[i];
        if (removed[i]) { t->data[i] = 0; dirty = 1; }
    }
    if (dirty) {
        bwrite(t);
        fs_order();
        for (long i = first; i < NINDIRECT; i++)
            if (removed[i]) free_tree(dev, removed[i], level - 1);
    }
    long rest = keep % step;
    if (rest && t->data[keep / step]) cut_tree(dev, t->data[keep / step], level - 1, rest);
    brelse(t);
}

/* Publish the new size and detach root pointers before releasing their blocks. */
static void cut_blocks(struct inode *ip, long len)
{
    long keep = (len + BSIZE - 1) / BSIZE, first = 0;
    long removed[NDIRECT + NLEVELS];
    int dirty = 0;
    for (int i = 0; i < NDIRECT + NLEVELS; i++) {
        int level = i < NDIRECT ? 0 : i - NDIRECT + 1;
        removed[i] = 0;
        if (ip->addrs[i] && first >= keep) {
            removed[i] = ip->addrs[i];
            ip->addrs[i] = 0;
            dirty = 1;
        }
        first += span(level);
    }
    ip->size = len;
    iupdate(ip);
    bfree_batch();                               /* bfree_flush at the end of the cut */
    if (dirty) {
        fs_order();
        for (int i = 0; i < NDIRECT + NLEVELS; i++)
            if (removed[i]) free_tree(ip->dev, removed[i], i < NDIRECT ? 0 : i - NDIRECT + 1);
    }
    first = NDIRECT;
    for (int level = 1; level <= NLEVELS; level++) {
        long b = ip->addrs[NDIRECT + level - 1], end = first + span(level);
        if (b && first < keep && keep < end) cut_tree(ip->dev, b, level, keep - first);
        first = end;
    }
    bfree_flush();
}

void itrunc(struct inode *ip)
{
    if (ip->inum >= PROC_INO || ip->type == T_DEV) return;
    cut_blocks(ip, 0);
}

/* set a file's length: shrink frees whole blocks past the end; grow
 * leaves a hole (readi reads zeros where no block is; balloc zeroes a
 * block when a write takes it). It wrote the zeros, 243 bytes a
 * writei, each with its block and the inode written out: iperf3's
 * 128 KiB buffer file took 6 s on the VisionFive 2's SD, and every test
 * waited for it. */
int itrunc_to(struct inode *ip, long len)
{
    if (len < 0) return -EINVAL;
    if (len == 0) { itrunc(ip); return 0; }
    if (len > MAXFILEBLOCKS * (long)BSIZE) return -EFBIG;
    if (len < ip->size) {
        cut_blocks(ip, len);
        /* zero the tail of the last kept block so a later grow reads zeros */
        long o = len % BSIZE, last = bmap(ip, (len - 1) / BSIZE, 0);
        if (o && last) {
            struct buf *b = bread_dev(ip->dev, last);
            kmemset((char *)b->data + o, 0, BSIZE - o);
            bwrite(b);
            brelse(b);
        }
        ip->mtime = epoch();
        iupdate(ip);
        return 0;
    }
    if (len == ip->size) return 0;
    if (fs_ro_inode(ip)) return -EROFS;
    ip->size = len;
    ip->mtime = epoch();
    iupdate(ip);
    return 0;
}

void iput(struct inode *ip)
{
    if (!ip) return;
    if (ip->inum >= PROC_INO) { ip->ref--; return; }
    if (ip->ref == 1 && ip->nlink <= 0 && ip->type) {
        itrunc(ip);
        ip->type = 0;
        iupdate(ip);
    }
    ip->ref--;
}

struct inode *ialloc(int dev, long type)
{
    if (mounts[dev].failed) return 0;
    for (long inum = 1; inum < SB(dev).ninodes; inum++) {
        struct buf *b = bread_dev(dev, SB(dev).inodestart + inum / IPB);
        struct dinode *d = dino(b, inum);
        if (d->type == 0) {
            kmemset((char *)d, 0, sizeof(struct dinode));
            d->type = type;
            d->mtime = epoch();
            d->uid = cur->uid;
            d->gid = cur->gid;
            d->mode = 0;                     /* set by the creator */
            bwrite(b);
            brelse(b);
            return iget_dev(dev, inum);
        }
        brelse(b);
    }
    return 0;
}

/* file block n -> disk block (0 = hole / no space) */
static long bmap(struct inode *ip, long n, int alloc)
{
    long *slot;
    int level = 0;
    if (n < NDIRECT) slot = &ip->addrs[n];
    else {
        n -= NDIRECT;
        for (level = 1; level <= NLEVELS && n >= span(level); level++) n -= span(level);
        if (level > NLEVELS) return 0;
        slot = &ip->addrs[NDIRECT + level - 1];
    }
    if (!*slot) {
        if (!alloc || !(*slot = balloc(ip->dev, level > 0 || ip->type == T_DIR))) return 0;
        iupdate(ip);
    }
    long blk = *slot;
    for (; level > 0; level--) {                 /* down the tree */
        long i = n / span(level - 1);
        n %= span(level - 1);
        struct buf *t = bread_dev(ip->dev, blk);
        long next = t->data[i];
        if (!next && alloc && (next = balloc(ip->dev, level > 1 || ip->type == T_DIR))) { t->data[i] = next; bwrite(t); }
        brelse(t);
        if (!next) return 0;
        blk = next;
    }
    return blk;
}

static long readi_blocks(struct inode *ip, int user, long dst, long off, long n);

long readi(struct inode *ip, int user, long dst, long off, long n)
{
    if (ip->dev == 0 && (ip->inum >= PROC_INO || (proc_root_ino && ip->inum == proc_root_ino) ||
                         (dev_root_ino && ip->inum == dev_root_ino)))
        return proc_read(ip, user, dst, off, n);
    return readi_blocks(ip, user, dst, off, n);
}

/* a directory /proc or /dev stands on, read as it is on the disk (its ..) */
long readi_disk(struct inode *ip, long dst, long off, long n) { return readi_blocks(ip, 0, dst, off, n); }

#define READ_AHEAD 64                   /* blocks of one read brought in together */

static long readi_blocks(struct inode *ip, int user, long dst, long off, long n)
{
    if (off < 0 || off >= ip->size) return 0;
    if (off + n > ip->size) n = ip->size - off;
    /* The blocks this read covers come in ahead of the copy, in runs of
     * consecutive ones a disk request (bio.c), two windows ahead: where
     * the disk starts a request without waiting (NVMe) the next window
     * comes in while this one is copied. A read that goes on where the
     * last one ended (ip->ra), however small (cat's), also reaches a
     * window past its end, from where the prefetches got to (ip->ra_end),
     * so the next reads find their blocks on the way. */
    long first = off / BSIZE, end = (off + n + BSIZE - 1) / BSIZE;
    long fend = (ip->size + BSIZE - 1) / BSIZE;
    int seq = first == ip->ra && first > 0;
    long limit = seq ? (end + READ_AHEAD < fend ? end + READ_AHEAD : fend) : n >= 2 * BSIZE ? end : 0;
    long ahead = seq && ip->ra_end > first ? ip->ra_end : first;   /* the file block the prefetches reached */
    ip->ra = end;
    long done = 0;
    while (done < n) {
        long fb = (off + done) / BSIZE;
        if (ahead < fb) ahead = fb;
        while (ahead < limit && ahead < fb + 2 * READ_AHEAD) {
            long cnt = limit - ahead, blocks[READ_AHEAD];
            if (cnt > READ_AHEAD) cnt = READ_AHEAD;
            for (long i = 0; i < cnt; i++) blocks[i] = bmap(ip, ahead + i, 0);
            bprefetch(ip->dev, blocks, cnt);
            ahead += cnt;
            ip->ra_end = ahead;
        }
        long blk = bmap(ip, (off + done) / BSIZE, 0);
        long o = (off + done) % BSIZE, k = BSIZE - o;
        if (k > n - done) k = n - done;
        if (blk) {
            struct buf *b = bread_dev(ip->dev, blk);
            char *src = (char *)b->data + o;
            int bad = 0;
            if (user) bad = copyout(cur, dst + done, src, k) < 0;
            else if (UNLOCKING()) kcopy_unlocked((char *)(dst + done), src, k);   /* b is held */
            else kmemcpy((char *)(dst + done), src, k);
            brelse(b);
            if (bad) return done ? done : -EFAULT;
        } else {
            char z[81];
            kmemset(z, 0, 81);
            for (long i = 0; i < k; i += 81) {
                long m = k - i < 81 ? k - i : 81;
                if (user) copyout(cur, dst + done + i, z, m);
                else kmemcpy((char *)(dst + done + i), z, m);
            }
        }
        done += k;
    }
    return n;
}

/* the slot that holds file block n's address: in the inode, or in an
 * indirect table (held in *tb, the caller writes and releases it); the
 * tables on the way are made as bmap makes them. 0 if one cannot be. */
static long *slot_ref(struct inode *ip, long n, struct buf **tb)
{
    *tb = 0;
    if (n < NDIRECT) return &ip->addrs[n];
    n -= NDIRECT;
    int level;
    for (level = 1; level <= NLEVELS && n >= span(level); level++) n -= span(level);
    if (level > NLEVELS) return 0;
    long *slot = &ip->addrs[NDIRECT + level - 1];
    if (!*slot) {
        if (!(*slot = balloc(ip->dev, 1))) return 0;
        iupdate(ip);
    }
    long blk = *slot;
    for (; level > 1; level--) {
        long i = n / span(level - 1);
        n %= span(level - 1);
        struct buf *t = bread_dev(ip->dev, blk);
        long next = t->data[i];
        if (!next && (next = balloc(ip->dev, 1))) { t->data[i] = next; bwrite(t); }
        brelse(t);
        if (!next) return 0;
        blk = next;
    }
    *tb = bread_dev(ip->dev, blk);
    return &(*tb)->data[n];
}

#define WRITE_RUN 64                    /* new whole blocks a step of writei takes at once */

/* writei's whole new blocks from file block fb on, at most want: one
 * bitmap write for the run, each block written once (not zeroed first,
 * nothing reads it before its data is there), then the pointers, one
 * write per table. Bytes taken (whole blocks), 0 when this does not
 * apply (the first block is mapped, the disk is full), -1 on a fault
 * in the caller's memory (nothing linked, the run freed). */
static long write_run(struct inode *ip, int user, long src, long fb, long want)
{
    long k = 0;
    while (k < want && !bmap(ip, fb + k, 0)) k++;
    if (!k) return 0;
    long first, got = balloc_run(ip->dev, k, &first);
    if (!got) return 0;
    struct buf *bs[WRITE_RUN];
    for (long i = 0; i < got; i++) {
        bs[i] = bnew_dev(ip->dev, first + i);
        int bad = 0;
        if (user) bad = copyin(cur, (char *)bs[i]->data, src + i * BSIZE, BSIZE) < 0;
        else kmemcpy((char *)bs[i]->data, (char *)(src + i * BSIZE), BSIZE);
        if (bad) {
            for (long j = 0; j <= i; j++) brelse(bs[j]);
            for (long j = 0; j < got; j++) bfree(ip->dev, first + j);
            return -1;
        }
    }
    bwrite_run(bs, got);                         /* the run in as few disk requests as it takes */
    for (long i = 0; i < got; i++) brelse(bs[i]);
    struct buf *table = 0;
    long linked = 0;
    for (; linked < got; linked++) {
        struct buf *tb;
        long *slot = slot_ref(ip, fb + linked, &tb);
        if (tb && table && tb != table) { bwrite(table); brelse(table); table = 0; }
        if (tb && tb == table) brelse(tb);           /* held already */
        else if (tb) table = tb;
        if (!slot) break;
        *slot = first + linked;
    }
    if (table) { bwrite(table); brelse(table); }
    for (long j = linked; j < got; j++) bfree(ip->dev, first + j);   /* no table for them */
    return linked * BSIZE;
}

long writei(struct inode *ip, int user, long src, long off, long n)
{
    if (ip->inum >= PROC_INO) return proc_write(ip, user, src, off, n);
    if (fs_ro_inode(ip)) return -EROFS;
    if (off < 0) return -EINVAL;
    if (off + n > MAXFILEBLOCKS * (long)BSIZE) return -EFBIG;
    long done = 0;
    while (done < n) {
        if ((off + done) % BSIZE == 0 && n - done >= BSIZE && ip->type != T_DIR) {
            long want = (n - done) / BSIZE;
            long r = write_run(ip, user, src + done, (off + done) / BSIZE, want < WRITE_RUN ? want : WRITE_RUN);
            if (r < 0) break;
            if (r > 0) { done += r; continue; }
        }
        long blk = bmap(ip, (off + done) / BSIZE, 1);
        if (!blk) break;
        long o = (off + done) % BSIZE, k = BSIZE - o;
        if (k > n - done) k = n - done;
        struct buf *b = bread_dev(ip->dev, blk);
        char *dst = (char *)b->data + o;
        int bad = 0;
        if (user) bad = copyin(cur, dst, src + done, k) < 0;
        else kmemcpy(dst, (char *)(src + done), k);
        if (!bad) bwrite(b);
        brelse(b);
        if (bad) break;
        done += k;
    }
    if (ip->type == T_DIR && done < n) return -ENOSPC;
    if (done > 0) ip->mtime = epoch();
    if (off + done > ip->size) ip->size = off + done;
    if (done > 0) iupdate(ip);
    if (done == 0 && n > 0) return -ENOSPC;
    return done;
}

/* ---- directories ---- */

static int name_eq(char *entname, char *name)
{
    for (int i = 0; i < DIRSIZ; i++) {
        if (entname[i] != name[i]) return 0;
        if (!name[i]) return 1;
    }
    return 1;
}

struct inode *dirlookup(struct inode *dp, char *name, long *poff)
{
    char de[DIRENT];
    if (dp->type != T_DIR) return 0;
    if (is_proc_dir(dp)) return proc_lookup(dp, name);
    if (!poff && dp == jail_root() && dp && !kstrcmp(name, "proc")) {   /* a jail's /proc (procfs.c filters it) */
        struct inode *pr = proc_root();
        if (pr) return pr;
    }
    if (tree_ino && !poff && dp->dev == 0) {    /* /usr is the base tree; its .. the root */
        struct inode *r = cur->tg ? cur->tg->root : 0;   /* under chroot: .. is /system's */
        if (dp->inum == ROOTINO && !kstrcmp(name, "usr")) return iget(tree_ino);
        if (dp->inum == tree_ino && !kstrcmp(name, "..") && (!r || r->inum == ROOTINO)) return iget(ROOTINO);
    }
    for (long off = 0; off < dp->size; off += DIRENT) {
        if (readi(dp, 0, (long)de, off, DIRENT) != DIRENT) break;
        long inum = getword(de);
        if (!inum) continue;
        if (name_eq(de + WORD, name)) {
            if (poff) *poff = off;
            return iget_dev(dp->dev, inum);
        }
    }
    return 0;
}

int namei_err = ENOENT;

/* may the current process access ip? want: 4 read, 2 write, 1 execute */
int permitted(struct inode *ip, int want)
{
    long bits;
    if (cur->uid == 0) {
        if (want == 1 && ip->type == T_FILE)          /* root still needs some x bit */
            return (ip->mode / 64) % 2 || (ip->mode / 8) % 2 || ip->mode % 2;
        return 1;
    }
    if (cur->uid == ip->uid) bits = ip->mode / 64 % 8;
    else if (cur->gid == ip->gid) bits = ip->mode / 8 % 8;
    else bits = ip->mode % 8;
    return (bits / want) % 2;
}

/* copy the next path element into name; returns the rest or 0 */
static char *skipelem(char *path, char *name, int *toolong)
{
    while (*path == '/') path++;
    if (!*path) return 0;
    char *s = path;
    while (*path && *path != '/') path++;
    long len = path - s;
    if (len > NAMEMAX) { *toolong = 1; len = NAMEMAX; }
    kmemcpy(name, s, len);
    name[len] = 0;
    while (*path == '/') path++;
    return path;
}

/* ---- mounts ----
 * A file system mounted on a directory hides it: a lookup that reaches
 * the directory goes on at the mounted root, and .. of that root goes
 * up from the directory. Each file system has its own inodes and
 * buffers (ip->dev, b->dev); links and renames stay inside one. */

int fs_covered(struct inode *ip)
{
    for (int d = 1; d < NMOUNT; d++)
        if (mounts[d].used && mounts[d].cover_dev == ip->dev && mounts[d].cover_inum == ip->inum) return d;
    return 0;
}

/* ip, or the root of what is mounted on it (ip is given up) */
static struct inode *mounted_on(struct inode *ip)
{
    int d;
    while (ip->type == T_DIR && (d = fs_covered(ip)) != 0) {
        iput(ip);
        ip = iget_dev(d, ROOTINO);
    }
    return ip;
}

/* mount the TFS on disk b on directory dir (its path on); the dev, or -errno */
long fs_mount(struct blkdev *b, struct inode *dir, char *on, int ro)
{
    long per = BSIZE / 512;
    if (BSIZE % 512 || b->max < per) return -ENODEV;   /* trivm's 2187-tryte blocks: not on byte disks */
    if (blkdev_busy(b)) return -EBUSY;
    if (dir->type != T_DIR) return -ENOTDIR;
    if (is_proc(dir) || fs_covered(dir) || (dir->dev && dir->inum == ROOTINO) || dir->inum == ROOTINO) return -EBUSY;
    int d = 1;
    while (d < NMOUNT && mounts[d].used) d++;
    if (d == NMOUNT) return -ENOSPC;
    struct mount *m = &mounts[d];
    kmemset((char *)m, 0, sizeof *m);
    m->disk = b;
    m->used = 1;
    m->ro = 1;
    struct buf *bb = bread_dev(d, 0);
    long magic = bb->data[0], super = bb->data[BOOT_SUPER];
    brelse(bb);
    long err = 0;
    if (m->failed || magic != BOOT_MAGIC || super <= 0 || super >= b->sectors / per) err = -EINVAL;
    else {
        m->sbno = super;
        bb = bread_dev(d, super);
        kmemcpy((char *)&m->sb, (char *)bb->data, sizeof m->sb);
        m->was_clean = bb->data[SB_STATE] == 1;
        brelse(bb);
        if (m->failed || m->sb.magic != FS_MAGIC || m->sb.nblocks > b->sectors / per || m->sb.nblocks <= m->sb.datastart)
            err = -EINVAL;
        else if (!ro && !m->was_clean) err = -EUCLEAN;   /* fsck it first, or mount it read-only */
    }
    if (err) {
        binval(d);
        m->used = 0;
        return err;
    }
    m->cover_dev = dir->dev;
    m->cover_inum = dir->inum;
    safestrcpy(m->on, on, sizeof m->on);
    b->mounted = 1;
    fs_serial = 1;                      /* a USB disk's requests sleep: file system calls take turns */
    if (!ro) { m->ro = 0; fs_setstate_dev(d, 0); }
    kprintf("trinix: /dev/%s mounted on %s%s\n", b->name, m->on, ro ? " (read-only)" : "");
    return d;
}

/* dev's mount read-only (clean on its disk) or read-write */
long fs_remount(int dev, int ro)
{
    struct mount *m = &mounts[dev];
    if (ro) {
        if (m->ro) return 0;
        if (files_writing(dev)) return -EBUSY;
        m->ro = 1;
        fs_setstate_dev(dev, 1);
    } else {
        if (!m->ro) return 0;
        if (m->failed) return -EIO;
        m->ro = 0;
        fs_setstate_dev(dev, 0);
    }
    return 0;
}

/* unmount dev: nothing on it in use (a cwd, an open file, a mount on
 * it), else EBUSY; force (its disk is gone) skips the clean mark */
long fs_unmount(int dev, int force)
{
    struct mount *m = &mounts[dev];
    if (dev <= 0 || dev >= NMOUNT || !m->used) return -EINVAL;
    for (int d = 1; d < NMOUNT; d++) if (mounts[d].used && mounts[d].cover_dev == dev) return -EBUSY;
    for (long c = 0; c < icache.n; c++)
        for (long k = 0; k < icache.per; k++) {
            struct inode *ip = (struct inode *)icache.dir[c] + k;
            if (ip->ref > 0 && ip->dev == dev) return -EBUSY;
        }
    if (!m->ro && !force) fs_setstate_dev(dev, 1);
    else if (!force && m->disk) blkdev_flush(m->disk);
    binval(dev);
    if (m->disk) m->disk->mounted = 0;
    kprintf("trinix: %s unmounted\n", m->on);
    m->used = 0;
    m->disk = 0;
    return 0;
}

/* blkdev.c: a mounted disk (a USB stick pulled) went away: its file
 * system fails from now on (reads give zeros, nothing is written); it
 * stays until it is unmounted */
void fs_disk_gone(struct blkdev *b)
{
    for (int d = 1; d < NMOUNT; d++)
        if (mounts[d].used && mounts[d].disk == b) {
            kprintf("trinix: the disk under %s went away; unmount it\n", mounts[d].on);
            mounts[d].disk = 0;
            mounts[d].failed = mounts[d].ro = 1;
        }
}

/* shutdown: every mounted file system clean, then the root */
void fs_unmount_all(void)
{
    for (int d = NMOUNT - 1; d >= 1; d--)
        if (mounts[d].used && !mounts[d].ro) { mounts[d].ro = 1; fs_setstate_dev(d, 1); }
    if (!root_ro) { root_ro = 1; fs_setstate(1); }
}

/* Resolve path starting at dir `base` (or root / cwd). Symlinks are
 * followed for every component except, when follow == 0, the last one;
 * a link restarts resolution with its target plus the rest of the path. */
static struct inode *namex_at(struct inode *base, char *path, int parent, char *name,
                              int follow, int depth)
{
    struct inode *ip, *next, *root = cur->tg ? cur->tg->root : 0;   /* chroot's, or 0 */
    struct inode *jroot = jail_root();             /* above any chroot inside it (jail.c) */
    int toolong = 0, base_owned = 0;
    if (!base && cur->atbase) { base = cur->atbase; cur->atbase = 0; base_owned = 1; }
    if (*path == '/') ip = root ? idup(root) : iget(ROOTINO);
    else ip = idup(base ? base : cur->tg->cwd);
    if (base_owned) iput(base);
    namei_err = ENOENT;
    while ((path = skipelem(path, name, &toolong)) != 0) {
        if (toolong || ip->type != T_DIR) { namei_err = toolong ? ENAMETOOLONG : ENOTDIR; iput(ip); return 0; }
        if (!permitted(ip, 1)) { namei_err = EACCES; iput(ip); return 0; }
        if (parent && *path == 0) return ip;
        if ((ip == root || ip == jroot) && !kstrcmp(name, "..")) next = idup(ip);   /* .. of the root is itself */
        else {
            if (ip->dev && ip->inum == ROOTINO && !kstrcmp(name, "..")) {   /* up out of a mounted one */
                struct mount *m = &mounts[ip->dev];
                struct inode *c = iget_dev(m->cover_dev, m->cover_inum);
                iput(ip);
                ip = c;
            }
            next = dirlookup(ip, name, 0);
            if (next) next = mounted_on(next);
        }
        if (!next) { iput(ip); return 0; }
        if (next->type == T_SYMLINK && (*path || follow)) {
            /* the link's target and the rest of the path: a frame, not
             * the kernel stack (a chain of links recurses 8 deep) */
            char *buf;
            long n = next->size;
            if (depth >= 8 || n <= 0 || n >= MAXPATH) { iput(next); iput(ip); return 0; }
            if (!(buf = frames_alloc(1))) { namei_err = ENOMEM; iput(next); iput(ip); return 0; }
            readi(next, 0, (long)buf, 0, n);
            iput(next);
            buf[n] = 0;
            if (*path) {
                buf[n] = '/';
                safestrcpy(buf + n + 1, path, MAXPATH);
            }
            next = namex_at(ip, buf, parent, name, follow, depth + 1);
            frame_unref(V2P(buf) / PAGE);
            iput(ip);
            return next;
        }
        iput(ip);
        ip = next;
    }
    if (parent) { iput(ip); return 0; }
    return ip;
}

struct inode *namei(char *path)
{
    char name[DIRSIZ];
    return namex_at(0, path, 0, name, 1, 0);
}

struct inode *namei_nofollow(char *path)
{
    char name[DIRSIZ];
    return namex_at(0, path, 0, name, 0, 0);
}

struct inode *nameiparent(char *path, char *name) { return namex_at(0, path, 1, name, 0, 0); }
