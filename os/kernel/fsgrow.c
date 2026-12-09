/* Grow the bitmap in place before the root is opened. As in tfs grow,
 * data in the way move and every reference to them is updated. Keeping
 * the copies within the old geometry lets fsck recover an interrupted grow. */
#include "kernel.h"

static void grow_sync(void)
{
    if (bflush() < 0) panic("root fs: grow flush failed");
}

/* Collect destinations before writing anything. Each lies past the
 * enlarged bitmap and is free in the old bitmap. */
static int plan_moves(long *move, long start)
{
    long src = sb.datastart, dst = start;
    struct buf *a = 0, *b = 0;
    int ok = 1;
    for (; src < start && src < sb.nblocks; src++) {
        long map = sb.bmapstart + src / BSIZE;
        if (!a || a->blockno != map) {
            if (a) brelse(a);
            a = bread(map);
        }
        if (!((char *)a->data)[src % BSIZE]) continue;
        for (; dst < sb.nblocks; dst++) {
            map = sb.bmapstart + dst / BSIZE;
            if (!b || b->blockno != map) {
                if (b) brelse(b);
                b = bread(map);
            }
            if (!((char *)b->data)[dst % BSIZE]) break;
        }
        if (dst == sb.nblocks) { ok = 0; break; }
        move[src - sb.datastart] = dst++;
    }
    if (a) brelse(a);
    if (b) brelse(b);
    return ok;
}

static long copy_moves(long *move, long count)
{
    long moved = 0;
    struct buf *map = 0;
    for (long i = 0; i < count; i++) {
        long dest = move[i];
        if (!dest) continue;
        struct buf *a = bread(sb.datastart + i), *b = bread(dest);
        kmemcpy(b->data, a->data, BSIZE);
        bwrite(b);
        brelse(b);
        brelse(a);
        long block = sb.bmapstart + dest / BSIZE;
        if (!map || map->blockno != block) {
            if (map) { bwrite(map); brelse(map); }
            map = bread(block);
        }
        ((char *)map->data)[dest % BSIZE] = 1;
        moved++;
    }
    if (map) { bwrite(map); brelse(map); }
    return moved;
}

static int move_pointer(long *slot, int level, long *move, long start)
{
    long block = *slot;
    if (block < sb.datastart || block >= sb.nblocks) return 0;
    if (block < start && move[block - sb.datastart]) *slot = move[block - sb.datastart];
    if (level) {
        struct buf *b = bread(*slot);
        int changed = 0;
        for (int i = 0; i < NINDIRECT; i++)
            changed |= move_pointer(b->data + i, level - 1, move, start);
        if (changed) bwrite(b);
        brelse(b);
    }
    return *slot != block;
}

static void move_inodes(long *move, long start)
{
    for (long bi = 0; bi < sb.ninodeblocks; bi++) {
        struct buf *b = bread(sb.inodestart + bi);
        struct dinode *inos = (struct dinode *)b->data;
        int changed = 0;
        for (int i = 0; i < IPB; i++) {
            struct dinode *ip = inos + i;
            if (!ip->type || ip->type == T_DEV) continue;
            for (int j = 0; j < NDIRECT + NLEVELS; j++)
                changed |= move_pointer(ip->addrs + j, j < NDIRECT ? 0 : j - NDIRECT + 1, move, start);
        }
        if (changed) bwrite(b);
        brelse(b);
    }
}

static void grow_bitmap(long maps, long start)
{
    long available = sb.nblocks > start ? sb.nblocks : start;
    for (long i = 0; i < maps; i++) {
        long lo = i * BSIZE, hi = lo + BSIZE;
        if (lo >= start && hi <= sb.nblocks) continue;
        struct buf *b = bread(sb.bmapstart + i);
        char *p = (char *)b->data;
        if (lo < start) kmemset(p, 1, start < hi ? start - lo : BSIZE);
        if (hi > available) {
            long from = available > lo ? available - lo : 0;
            kmemset(p + from, 0, BSIZE - from);
        }
        bwrite(b);
        brelse(b);
    }
}

void fs_grow_root(long sbno, long blocks)
{
    long old = sb.nblocks;
    if (blocks <= old || old <= 0 || sb.bmapstart <= 0 ||
        sb.nbmap != (old - 1) / BSIZE + 1 || sb.datastart != sb.bmapstart + sb.nbmap ||
        sb.datastart >= old) return;
    long maps = (blocks - 1) / BSIZE + 1, start = sb.bmapstart + maps;
    long count = maps - sb.nbmap;
    int pages = (count * WORD + PAGE - 1) / PAGE;
    long *move = pages ? (long *)frames_alloc(pages) : 0;
    if (pages && !move) {
        kprintf("  root fs: grow skipped (no memory for relocation)\n");
        return;
    }
    if (!count || plan_moves(move, start)) {
        fs_setstate(0);
        grow_sync();
        long moved = copy_moves(move, count);
        grow_sync();
        if (moved) move_inodes(move, start);
        grow_sync();
        grow_bitmap(maps, start);
        grow_sync();
        struct buf *b = bread(sbno);
        sb.nblocks = blocks;
        sb.nbmap = maps;
        sb.datastart = start;
        kmemcpy(b->data, &sb, sizeof sb);
        b->data[SB_STATE] = 1;
        bwrite(b);
        brelse(b);
        grow_sync();
        kprintf("  root fs: grew from %ld to %ld blocks (%ld data blocks moved)\n", old, blocks, moved);
    } else kprintf("  root fs: grow skipped (not enough free blocks for relocation)\n");
    for (int i = 0; i < pages; i++) frame_unref(V2P((char *)move) / PAGE + i);
}
