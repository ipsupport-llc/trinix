/* tfsgrow.h - moving data blocks and growing a disk, for the host tool
 * tfs over either layout of tfscore.h (tfs.c and tfs8.c include it;
 * tfsboot.h's upgrade moves blocks too). */
#ifndef TFSGROW_H
#define TFSGROW_H

/* the pointers in the tree at b (level >= 1) that moved */
static void remap_tree(long b, int level, long *remap, long newdata)
{
    long w[BW];
    int changed = 0;
    bread(b, w);
    for (int k = 0; k < BW; k++) {
        if (w[k] > 0 && w[k] < newdata && remap[w[k]]) { w[k] = remap[w[k]]; changed = 1; }
        if (w[k] && level > 1) remap_tree(w[k], level - 1, remap, newdata);
    }
    if (changed) bwrite(b, w);
}

/* move the used blocks in [lo, hi) to free ones at hi and above (nbm
 * marks what is taken, n blocks in all) and point every inode and
 * indirect block at the new places; returns how many moved */
static long move_blocks(long lo, long hi, long *nbm, long n)
{
    long *remap = calloc(hi, sizeof(long)), w[BW], next = hi, moved = 0;
    if (!remap) die("out of memory", 0);
    for (long b = lo; b < hi; b++) {
        if (!bm[b]) continue;
        while (next < n && nbm[next]) next++;
        if (next >= n) die("no room to move the first data blocks", 0);
        nbm[next] = 1;
        bread(b, w);
        bwrite(next, w);
        remap[b] = next;
        moved++;
    }
    if (moved)
        for (long i = 1; i < sb[2]; i++) {
            long ino[27];
            iread(i, ino);
            if (!ino[I_TYPE] || ino[I_TYPE] == T_DEV) continue;
            int changed = 0;
            for (int k = 0; k < NDIRECT + NLEVELS; k++) {
                long *slot = &ino[I_ADDR + k];
                if (*slot > 0 && *slot < hi && remap[*slot]) { *slot = remap[*slot]; changed = 1; }
                if (*slot && k >= NDIRECT) remap_tree(*slot, k - NDIRECT + 1, remap, hi);
            }
            if (changed) iwrite(i, ino);
        }
    free(remap);
    return moved;
}

/* grow the disk to n blocks and, with ninodes above what it has, its
 * inode table: the table grows in place, the bitmap and the start of
 * the data move up, and the used blocks in the way move to free ones
 * further on (move_blocks), every pointer to them changed */
static void cmd_grow(long n, long ninodes)
{
    long oldn = sb[1], oldmap = sb[6], oldib = sb[4], olddata = sb[7], oldino = sb[2];
    if (n < oldn) n = oldn;
    long newib = ninodes > oldino ? (ninodes + IPB - 1) / IPB : oldib;
    if (n == oldn && newib == oldib) {
        fprintf(stderr, "tfs: the disk has %ld blocks and %ld inodes already\n", oldn, oldino);
        return;
    }
    long newmap = (n + BT - 1) / BT;
    bmap_load();
    long z[BW], w[BW];
    memset(z, 0, sizeof z);
    for (long b = oldn; b < n; b++) bwrite(b, z);
    long newbmap = sb[3] + newib, newdata = newbmap + newmap;
    if (newdata >= n) die("too many inodes for the disk", 0);
    long *nbm = calloc(newmap * BT, sizeof(long));
    if (!nbm) die("out of memory", 0);
    for (long b = 0; b < oldn; b++) nbm[b] = bm[b];
    for (long b = 0; b < newdata; b++) nbm[b] = 1;
    long moved = move_blocks(olddata, newdata, nbm, n);
    for (long b = sb[3] + oldib; b < newbmap; b++) bwrite(b, z);   /* the new inodes: free (after the move) */
    sb[1] = n;
    sb[2] = newib * IPB;
    sb[4] = newib;
    sb[5] = newbmap;
    sb[6] = newmap;
    sb[7] = newdata;
    bread(sbno, w);
    memcpy(w, sb, sizeof sb);
    bwrite(sbno, w);
    for (long bb = 0; bb < newmap; bb++) twrite(sb[5] + bb, nbm + bb * BT);
    free(bm);                                    /* the old bitmap is gone: nothing to flush */
    free(bm_dirty);
    bm = 0;
    printf("tfs: %ld -> %ld blocks (%ld more bitmap blocks, %ld data blocks moved)", oldn, n, newmap - oldmap, moved);
    if (sb[2] != oldino) printf(", %ld -> %ld inodes", oldino, sb[2]);
    printf("\n");
    free(nbm);
}

#endif
