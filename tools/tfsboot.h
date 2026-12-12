/* tfsboot.h - the boot block for the host tool tfs, on both disk
 * formats (tfs.c for trivm's TFS, tfs8.c with TFS8 for the binary TFS):
 * two kernel slots A and B, installing a kernel into one, showing and
 * changing the slots, and (trivm) upgrading a disk of the first format
 * (one kernel in 243 blocks) in place. The format is <sys/boot.h>; the
 * firmware (os/boot) and kinstall (os/sbin/kinstall.c) read and write
 * the same words. The includer defines read_kernel(path, hdr): the
 * kernel's words, with hdr[1] its entry, hdr[2] its load address and
 * hdr[3] its size in words (a raw TRX on trivm, an ELF file in 8-byte
 * words on a binary machine). */
#ifdef __trinix__
#include <sys/boot.h>                  /* inside trinix (newfs, the self-build) */
#else
#include "../os/include/sys/boot.h"
#endif

static long *slot_of(long *bb, long s) { return bb + BB_SLOT + s * BB_SLOTW; }

/* the build id in a kernel image: "#812 7f26fd0" after "C compiler) "
 * in its version string (os/kernel/procfs.c); 0-ended, one per word */
static void find_build(long *k, long words, long *out)
{
    static const char key[] = "C compiler) #";
    long kl = (long)strlen(key), m = 0, n = words * WU;
    memset(out, 0, SL_BUILDN * sizeof(long));
    for (long i = 0; i < n; i++) {
        long t = unit_at(k, i);
        if (t != key[m]) { m = t == key[0]; continue; }
        if (++m < kl) continue;
        long o = 0, spaces = 0;
        out[o++] = '#';
        for (long j = i + 1; j < n && o < SL_BUILDN - 1; j++) {
            t = unit_at(k, j);
            if (t <= 0 || t == '\n' || (t == ' ' && ++spaces == 2)) break;
            out[o++] = t;
        }
        return;
    }
}

static long image_sum(long *k, long words)
{
    long ab[2] = { 0, 0 };
    boot_sum_step(ab, k, words);
    return boot_sum_end(ab);
}

/* the sum of what slot s holds on the disk */
static long disk_sum(long *sl)
{
    long ab[2] = { 0, 0 }, w[BW];
    for (long b = 0; b * BW < sl[SL_WORDS]; b++) {
        bread(sl[SL_START] + b, w);
        long n = sl[SL_WORDS] - b * BW;
        boot_sum_step(ab, w, n < BW ? n : BW);
    }
    return boot_sum_end(ab);
}

/* slot s becomes the active one; words 1..5 mirror it for old readers */
static void bb_activate(long *bb, long s)
{
    long *sl = slot_of(bb, s);
    bb[BB_ACTIVE] = s;
    bb[BB_START] = sl[SL_START];
    bb[BB_BLOCKS] = sl[SL_BLOCKS];
    bb[BB_WORDS] = sl[SL_WORDS];
    bb[BB_LOAD] = sl[SL_LOAD];
    bb[BB_ENTRY] = sl[SL_ENTRY];
}

/* a boot block of the current format: slot A from block 1, slot B after
 * it, each `size` blocks, both empty */
static void bb_new(long *bb, long size, long super)
{
    memset(bb, 0, BW * sizeof(long));
    bb[0] = BB_MAGIC;
    bb[BB_SUPER] = super;
    bb[BB_VER] = BB_VERSION;
    bb[BB_MAXTRIES] = BB_DEFTRIES;
    bb[BB_TREE] = bb[BB_TREE + 1] = 0;            /* both slots on /system/A until an update */
    for (long s = 0; s < 2; s++) {
        slot_of(bb, s)[SL_START] = 1 + s * size;
        slot_of(bb, s)[SL_BLOCKS] = size;
    }
    bb_activate(bb, 0);
}

/* write kernel k into slot s and record it there */
static void slot_write(long *bb, long s, long *k, long *hdr, long state)
{
    long *sl = slot_of(bb, s), w[BW];
    long nb = (hdr[3] + BW - 1) / BW;
    if (nb > sl[SL_BLOCKS]) die("kernel larger than a kernel slot", 0);
    for (long b = 0; b < nb; b++) {
        memset(w, 0, sizeof w);
        for (long i = 0; i < BW && b * BW + i < hdr[3]; i++) w[i] = k[b * BW + i];
        bwrite(sl[SL_START] + b, w);
    }
    bb[BB_GEN]++;
    sl[SL_WORDS] = hdr[3];
    sl[SL_LOAD] = hdr[2];
    sl[SL_ENTRY] = hdr[1];
    sl[SL_SUM] = image_sum(k, hdr[3]);
    sl[SL_STATE] = state;
    sl[SL_GEN] = bb[BB_GEN];
    sl[SL_TIME] = tfs_now();
    find_build(k, hdr[3], sl + SL_BUILD);
}

static void cmd_put(const char *host, const char *path, int raw);

/* tfs kernel IMG KERNEL.trx [MAP]: like kinstall. The kernel goes into
 * the slot that is not the active one (or over the active one when that
 * is itself an unconfirmed trial, so the last good kernel stays), as a
 * trial, and becomes the active slot. Nothing is written when the
 * active slot holds this kernel already. MAP, the kernel's symbols, goes
 * to /boot/kernel.<slot>.map, which insmod links modules against. */
static void put_kernel(const char *kpath, const char *map)
{
    long hdr[8], bb[BW];
    long *k = read_kernel(kpath, hdr);
    bread(0, bb);
#ifdef TFS8
    if (bb[BB_VER] != BB_VERSION) die("no kernel slots on this disk (an old binary TFS: make a new one)", 0);
#endif
    if (bb[BB_VER] != BB_VERSION) {               /* the first format: one kernel */
        long w[BW], nb = (hdr[3] + BW - 1) / BW;
        if (nb > bb[BB_BLOCKS]) die("kernel larger than the old kernel area (tfs upgrade IMG makes room)", kpath);
        for (long b = 0; b < nb; b++) {
            memset(w, 0, sizeof w);
            for (long i = 0; i < BW && b * BW + i < hdr[3]; i++) w[i] = k[b * BW + i];
            bwrite(bb[BB_START] + b, w);
        }
        bb[BB_WORDS] = hdr[3];
        bb[BB_LOAD] = hdr[2];
        bb[BB_ENTRY] = hdr[1];
        bwrite(0, bb);
        free(k);
        return;
    }
    long act = bb[BB_ACTIVE], *a = slot_of(bb, act), t = act;
    const char *te = getenv("TFS_TREE");
    long tree = te && (te[0] == 'A' || te[0] == 'B') && !te[1] ? te[0] - 'A' : bb[BB_TREE + act];
    if (!(a[SL_WORDS] == hdr[3] && a[SL_ENTRY] == hdr[1] && a[SL_LOAD] == hdr[2] &&
          a[SL_SUM] == image_sum(k, hdr[3]) && a[SL_STATE] != SLOT_BAD && bb[BB_TREE + act] == tree)) {
        t = a[SL_STATE] == SLOT_TRIAL ? act : 1 - act;
        slot_write(bb, t, k, hdr, SLOT_TRIAL);
        bb[BB_TREE + t] = tree;                    /* an update: the tree it wrote; else the running one */
        bb_activate(bb, t);
        bb[BB_TRIES] = 0;
        bwrite(0, bb);
        printf("tfs: kernel in slot %c (on trial: the BIOS goes back to slot %c if it never starts well)\n",
               (int)('A' + t), (int)('A' + 1 - t));
    }
    if (map) {
        char p[32];
        snprintf(p, sizeof p, "/boot/kernel.%c.map", (int)('A' + t));
        cmd_put(map, p, 0);
    }
    free(k);
}

static void show_boot(void)
{
    long bb[BW];
    bread(0, bb);
    if (bb[BB_VER] != BB_VERSION) {
        printf("format 0 (one kernel), superblock %ld\nkernel: blocks %ld-%ld, %ld words\n",
               bb[BB_SUPER], bb[BB_START], bb[BB_START] + bb[BB_BLOCKS] - 1, bb[BB_WORDS]);
        return;
    }
    static const char *st[] = { "empty", "good", "trial", "bad" };
    printf("format %ld (slots A and B), superblock %ld\n", bb[BB_VER], bb[BB_SUPER]);
    printf("active %c, tries %ld of %ld, generation %ld\n", (int)('A' + bb[BB_ACTIVE]),
           bb[BB_TRIES], bb[BB_MAXTRIES], bb[BB_GEN]);
    for (long s = 0; s < 2; s++) {
        long *sl = slot_of(bb, s);
        printf("slot %c: blocks %ld-%ld, %s", (int)('A' + s), sl[SL_START],
               sl[SL_START] + sl[SL_BLOCKS] - 1, sl[SL_STATE] >= 0 && sl[SL_STATE] < 4 ? st[sl[SL_STATE]] : "?");
        if (sl[SL_WORDS] > 0) {
            printf(", gen %ld, ", sl[SL_GEN]);
            for (int i = 0; i < SL_BUILDN && sl[SL_BUILD + i]; i++) putchar((int)sl[SL_BUILD + i]);
            printf(sl[SL_BUILD] ? ", %ld words, checksum %s" : "%ld words, checksum %s",
                   sl[SL_WORDS], disk_sum(sl) == sl[SL_SUM] ? "ok" : "BAD");
        }
        if (dirlookup(1, "system")) printf(", tree %c", (int)('A' + (bb[BB_TREE + s] == 1)));
        putchar('\n');
    }
}

/* tfs boot IMG active A|B (that slot, as good, tries cleared) or
 * tfs boot IMG tries N */
static void set_boot(const char *what, const char *v)
{
    long bb[BW];
    bread(0, bb);
    if (bb[BB_VER] != BB_VERSION) die("an old boot block (one kernel): tfs upgrade IMG first", 0);
    if (!strcmp(what, "active") && (v[0] == 'A' || v[0] == 'B') && !v[1]) {
        long s = v[0] - 'A';
        if (slot_of(bb, s)[SL_WORDS] <= 0) die("that slot is empty", v);
        slot_of(bb, s)[SL_STATE] = SLOT_GOOD;
        bb_activate(bb, s);
        bb[BB_TRIES] = 0;
    } else if (!strcmp(what, "tries") && atol(v) > 0) bb[BB_MAXTRIES] = atol(v);
    else die("usage: tfs boot IMG [active A|B | tries N]", 0);
    bwrite(0, bb);
}

#ifndef TFS8
/* tfs upgrade IMG: a disk of the first format (one kernel in blocks
 * 1..243) gets two slots of BB_SLOTSIZE blocks. The superblock, inodes
 * and bitmap move up by the difference; the data blocks in the way move
 * to free space first (as in grow). The kernel stays where it is, as
 * slot A, good; slot B is empty. */
static void cmd_upgrade(void)
{
    long bb[BW], w[BW];
    bread(0, bb);
    if (bb[BB_VER] == BB_VERSION) { printf("tfs: the disk has slots A and B already\n"); return; }
    long super = bb[BB_SUPER], nsuper = 1 + 2 * BB_SLOTSIZE, d = nsuper - super;
    if (d <= 0 || bb[BB_START] != 1) die("unexpected boot block", 0);
    bmap_load();
    long n = sb[1], newdata = sb[7] + d, used = 0, freed = 0;
    for (long b = sb[7]; b < n; b++) {
        if (b < newdata && bm[b]) used++;
        if (b >= newdata && !bm[b]) freed++;
    }
    if (newdata >= n || used > freed) die("not enough free space to make room (tfs grow IMG first)", 0);
    long *nbm = calloc(sb[6] * BT, sizeof(long));
    if (!nbm) die("out of memory", 0);
    for (long b = 0; b < n; b++) nbm[b] = b < newdata ? 1 : bm[b];
    long moved = move_blocks(sb[7], newdata, nbm, n);
    for (long b = sb[7] - 1; b >= super; b--) {   /* superblock, inodes, bitmap: up by d */
        bread(b, w);
        bwrite(b + d, w);
    }
    sb[3] += d;
    sb[5] += d;
    sb[7] = newdata;
    sbno = nsuper;
    bread(sbno, w);
    memcpy(w, sb, sizeof sb);
    bwrite(sbno, w);
    for (long bb2 = 0; bb2 < sb[6]; bb2++) twrite(sb[5] + bb2, nbm + bb2 * BT);
    free(bm);                                    /* the old bitmap moved: nothing to flush */
    free(bm_dirty);
    bm = 0;
    free(nbm);
    long words = bb[BB_WORDS], load = bb[BB_LOAD], entry = bb[BB_ENTRY];
    bb_new(bb, BB_SLOTSIZE, nsuper);
    long *a = slot_of(bb, 0);
    long *k = calloc(words + BW, sizeof(long));
    for (long b = 0; b * BW < words; b++) bread(1 + b, k + b * BW);
    a[SL_WORDS] = words;
    a[SL_LOAD] = load;
    a[SL_ENTRY] = entry;
    a[SL_SUM] = image_sum(k, words);
    a[SL_STATE] = SLOT_GOOD;
    a[SL_GEN] = bb[BB_GEN] = 1;
    a[SL_TIME] = tfs_now();
    find_build(k, words, a + SL_BUILD);
    free(k);
    bb_activate(bb, 0);
    bwrite(0, bb);
    long mi = namei("/boot/kernel.map");          /* slot A's symbols, for insmod */
    if (mi && !namei("/boot/kernel.A.map")) {
        long ino[27], dir;
        char last[256];
        iread(mi, ino);
        long *m = malloc((ino[I_SIZE] + 1) * sizeof(long));
        readi(mi, 0, m, ino[I_SIZE]);
        dir = nameiparent("/boot/kernel.A.map", last);
        long ni = ialloc(T_FILE), size = ino[I_SIZE];
        iread(ni, ino);
        ino[I_NLINK] = 1;
        ino[I_MODE] = 0644;
        ino[I_MTIME] = tfs_now();
        iwrite(ni, ino);
        dirlink(dir, last, ni);
        writei(ni, 0, m, size);
        free(m);
    }
    printf("tfs: upgraded: slots A and B of %d blocks, the superblock at %ld (%ld data blocks moved)\n",
           BB_SLOTSIZE, nsuper, moved);
}
#endif
