/* tfsck.h - the TFS checker, shared by tfs (the host tool) and fsck
 * (inside trinix), over either layout of tfscore.h (included first). */
#ifndef TFSCK_H
#define TFSCK_H

/* ---- fsck: check (and with -y repair) a file system image ----
 *
 * 1. inodes: type, block pointers inside the data area, no block owned
 *    twice (a block claimed again, by another inode or by the same
 *    one, stays with the first claim; every later claim gets a copy);
 * 2. the directory tree from the root: entries name inodes in use,
 *    "." and ".." are right, no directory is reachable twice;
 * 3. the block bitmap matches the blocks inodes own (repaired before
 *    anything is allocated);
 * 4. inodes in use that no entry names go to /lost+found as #inum;
 * 5. link counts: a file's nlink is the number of entries naming it; a
 *    directory's is 1 (its entry in the parent) + its subdirectories
 *    (the root: 2 + subdirectories).
 * Exit status: 0 clean, 1 errors repaired, 4 errors left. */

static int fix, nerr, nfixed;
static char *dupino;           /* inodes that claimed a block already claimed */
static char *walked;           /* blocks the copying walk has met */
static long copy_next;         /* where the search for a free block goes on */

static void problem3(int fixable, const char *fmt, long a, long b, long c)
{
    printf("  ");
    printf(fmt, a, b, c);
    nerr++;
    if (fix && fixable) { printf("  [fixed]"); nfixed++; }
    printf("\n");
}

static void problem(int fixable, const char *fmt, long a, long b)
{
    printf("  ");
    printf(fmt, a, b);
    nerr++;
    if (fix && fixable) { printf("  [fixed]"); nfixed++; }
    printf("\n");
}

static long dent_inum(long *e) { return DENT_INUM(e); }

static void dent_name(long *e, char *out)
{
    int k = 0;
    for (; k < NAMELEN && e[WU + k]; k++) out[k] = e[WU + k] > 0 && e[WU + k] < 128 ? (char)e[WU + k] : '?';
    out[k] = 0;
}

/* fsck: the tree at b (level 0: a data block) belongs to inode i;
 * 0 when b lies outside the data area (the pointer is to be dropped) */
static int claim_tree(long i, long b, int level, long data, long nblocks, long *owner, long *used, int fix)
{
    if (b < data || b >= nblocks) {
        problem(1, "inode %ld: block pointer %ld outside the data area (dropped)", i, b);
        return 0;
    }
    if (owner[b]) {
        problem3(1, "block %ld is used by inodes %ld and %ld (copied)", b, owner[b], i);
        dupino[i] = 1;
    } else { owner[b] = i; (*used)++; }
    if (level > 0) {
        long w[BW];
        int dirty = 0;
        bread(b, w);
        for (long j = 0; j < BW; j++)
            if (w[j] && !claim_tree(i, w[j], level - 1, data, nblocks, owner, used, fix) && fix) {
                w[j] = 0;
                dirty = 1;
            }
        if (dirty) bwrite(b, w);
    }
    return 1;
}

/* a copy of block b for inode i, in a block that no inode owns and the
 * bitmap marks free (it is marked used at once); 0 when there is none */
static long copy_block(long i, long b, long nblocks, long *owner)
{
    long t[BT], w[BW];
    for (; copy_next < nblocks; copy_next++) {
        long nb = copy_next;
        if (owner[nb]) continue;
        tread(sb[5] + nb / BT, t);
        if (t[nb % BT]) continue;
        t[nb % BT] = 1;
        twrite(sb[5] + nb / BT, t);
        if (bm) bm[nb] = 1;
        bread(b, w);
        bwrite(nb, w);
        owner[nb] = i;
        copy_next++;
        return nb;
    }
    return 0;
}

/* inode i's pointer *p to a tree of the given level (0: a data block):
 * a block i does not own, or meets a second time, is copied, and so is
 * what it points to; 1 when *p changed */
static int unshare(long i, long *p, int level, long nblocks, long *owner, long *used)
{
    long b = *p;
    int changed = 0;
    if (owner[b] != i || walked[b]) {
        long nb = copy_block(i, b, nblocks, owner);
        if (!nb) {
            problem(0, "inode %ld: no free block for a copy of block %ld", i, b);
            return 0;
        }
        *p = b = nb;
        (*used)++;
        changed = 1;
    }
    walked[b] = 1;
    if (level > 0) {
        long w[BW];
        int dirty = 0;
        bread(b, w);
        for (long j = 0; j < BW; j++)
            if (w[j] && unshare(i, &w[j], level - 1, nblocks, owner, used)) dirty = 1;
        if (dirty) bwrite(b, w);
    }
    return changed;
}

static int cmd_fsck(int repair)
{
    long ninodes = sb[2], nblocks = sb[1], data = sb[7];
    long *owner = calloc(nblocks, sizeof(long));
    long *refs = calloc(ninodes, sizeof(long));
    long *subdirs = calloc(ninodes, sizeof(long));
    long *parent = calloc(ninodes, sizeof(long));
    char *seen = calloc(ninodes, 1);
    long *queue = malloc(ninodes * sizeof(long));
    long ino[27], used_inodes = 0, used_blocks = 0, i, k;
    dupino = calloc(ninodes, 1);
    walked = calloc(nblocks, 1);
    copy_next = data;
    fix = repair;
    printf("file system %s\n", sb[SB_STATE] == 1 ? "marked clean" : "not marked clean");
    printf("phase 1: inodes and blocks\n");
    for (i = 1; i < ninodes; i++) {
        iread(i, ino);
        if (ino[0] == 0) continue;
        if (ino[0] != T_DIR && ino[0] != T_FILE && ino[0] != T_DEV && (ino[0] < 4 || ino[0] > 6)) {   /* 4 fifo, 5 symlink, 6 socket */
            problem(1, "inode %ld: bad type %ld (cleared)", i, ino[0]);
            if (fix) { memset(ino, 0, sizeof ino); iwrite(i, ino); }
            continue;
        }
        used_inodes++;
        int dirty = 0;
        if (ino[I_TYPE] != T_DEV)
            for (k = 0; k < NDIRECT + NLEVELS; k++) {
                long *slot = &ino[I_ADDR + k];
                if (*slot && !claim_tree(i, *slot, k < NDIRECT ? 0 : k - NDIRECT + 1, data, nblocks, owner,
                                         &used_blocks, fix)) {
                    if (fix) { *slot = 0; dirty = 1; }
                }
            }
        if (ino[2] < 0 || ino[2] > MAXBLOCKS * BT) {
            problem(1, "inode %ld: impossible size %ld (set to 0)", i, ino[2]);
            if (fix) { ino[2] = 0; dirty = 1; }
        }
        if (dirty) iwrite(i, ino);
    }
    /* now that every claim is known: copies for the later claims */
    for (i = 1; fix && i < ninodes; i++) {
        if (!dupino[i]) continue;
        int dirty = 0;
        iread(i, ino);
        for (k = 0; k < NDIRECT + NLEVELS; k++)
            if (ino[I_ADDR + k] &&
                unshare(i, &ino[I_ADDR + k], k < NDIRECT ? 0 : k - NDIRECT + 1, nblocks, owner, &used_blocks))
                dirty = 1;
        if (dirty) iwrite(i, ino);
    }

    printf("phase 2: directory tree\n");
    long head = 0, tail = 0;
    iread(1, ino);
    if (ino[0] != T_DIR) { printf("  the root (inode 1) is not a directory; giving up\n"); return 4; }
    queue[tail++] = 1;
    seen[1] = 1;
    parent[1] = 1;
    while (head < tail) {
        long d = queue[head++], dino_[27], e[DIRENT];
        iread(d, dino_);
        int has_dot = 0, has_dotdot = 0;
        for (long off = 0; off < dino_[2]; off += DIRENT) {
            char name[NAMELEN + 1];
            readi(d, off, e, DIRENT);
            long n = dent_inum(e);
            if (!n) continue;
            dent_name(e, name);
            long ci[27];
            int bad = n < 1 || n >= ninodes;
            if (!bad) { iread(n, ci); bad = ci[0] == 0; }
            if (bad) {
                printf("  ");
                printf("directory %ld: entry \"%s\" names a free or invalid inode %ld", d, name, n);
                nerr++;
                if (fix) { memset(e, 0, sizeof e); writei(d, off, e, DIRENT); printf("  [removed]"); nfixed++; }
                printf("\n");
                continue;
            }
            if (!strcmp(name, ".")) {
                has_dot = 1;
                if (n != d) {
                    problem(1, "directory %ld: \".\" is %ld", d, n);
                    if (fix) { DENT_SET(e, d); writei(d, off, e, DIRENT); }
                }
                continue;
            }
            if (!strcmp(name, "..")) {
                has_dotdot = 1;
                long want = parent[d];
                if (n != want) {
                    problem3(1, "directory %ld: \"..\" is %ld, the parent is %ld", d, n, want);
                    if (fix) { DENT_SET(e, want); writei(d, off, e, DIRENT); }
                    n = want;
                }
                if (d != 1) refs[n]++;               /* a parent's link from its child */
                continue;
            }
            refs[n]++;
            if (ci[0] == T_DIR) {
                if (seen[n]) { problem(0, "directory %ld is reachable twice (again from %ld)", n, d); continue; }
                seen[n] = 1;
                parent[n] = d;
                subdirs[d]++;
                queue[tail++] = n;
            }
        }
        if (!has_dot) problem(0, "directory %ld has no \".\"%s", d, (long)"");
        if (!has_dotdot) problem(0, "directory %ld has no \"..\"%s", d, (long)"");
    }

    printf("phase 3: block bitmap\n");
    long leaked = 0, lost = 0;
    for (long bb = 0; bb < sb[6]; bb++) {
        long t[BT];
        int dirty = 0;
        tread(sb[5] + bb, t);
        for (k = 0; k < BT; k++) {
            long b = bb * BT + k;
            if (b < data || b >= nblocks) continue;
            int used = owner[b] != 0;
            if (used && t[k] == 0) { lost++; if (fix) { t[k] = 1; dirty = 1; } }
            if (!used && t[k] != 0) { leaked++; if (fix) { t[k] = 0; dirty = 1; } }
        }
        if (dirty) twrite(sb[5] + bb, t);
    }
    if (lost) problem(1, "%ld blocks in use are marked free%s", lost, (long)"");
    if (leaked) problem(1, "%ld blocks marked in use belong to no file%s", leaked, (long)"");


    printf("phase 4: unreferenced inodes\n");
    long lf = 0;
    for (i = 2; i < ninodes; i++) {
        iread(i, ino);
        if (ino[0] == 0 || refs[i] || seen[i] || i == lf) continue;
        if (ino[0] == T_DIR) {
            problem(0, "directory %ld is not in the tree%s", i, (long)"");
            continue;
        }
        printf("  inode %ld (type %ld, %ld " UNITS ") is not in any directory", i, ino[0], ino[2]);
        nerr++;
        if (fix) {
            char name[NAMELEN];
            if (!lf) {
                lf = dirlookup(1, "lost+found");
                if (!lf) {                   /* the bitmap is right by now */
                    make_dir(1, "lost+found");
                    lf = dirlookup(1, "lost+found");
                    seen[lf] = 1;
                    parent[lf] = 1;
                    subdirs[1]++;
                    refs[lf] = 1;
                }
            }
            snprintf(name, sizeof name, "#%ld", i);
            dirlink(lf, name, i);
            refs[i] = 1;
            printf("  [moved to /lost+found/%s]", name);
            nfixed++;
        }
        printf("\n");
    }

    printf("phase 5: link counts\n");
    for (i = 1; i < ninodes; i++) {
        iread(i, ino);
        if (ino[0] == 0) continue;
        long want = ino[0] == T_DIR ? (i == 1 ? 2 + subdirs[1] : refs[i]) : refs[i];
        if (ino[0] == T_DIR && i != 1 && !seen[i]) continue;   /* reported above */
        if (ino[1] != want) {
            problem3(1, "inode %ld: link count %ld, should be %ld", i, ino[1], want);
            if (fix) { ino[1] = want; iwrite(i, ino); }
        }
    }

    printf("%ld/%ld inodes, %ld/%ld data blocks in use; ", used_inodes, ninodes - 1,
           used_blocks, nblocks - data);
    if (!nerr) printf("clean\n");
    else printf("%d problem%s, %d fixed%s\n", nerr, nerr == 1 ? "" : "s", nfixed,
                !fix ? " (run with -y to repair)" : "");
    if (fix && nfixed == nerr && sb[SB_STATE] != 1) { set_state(1); printf("marked clean\n"); }
    else if (!fix && !nerr && sb[SB_STATE] != 1) printf("(not marked clean: -y marks it)\n");
    return !nerr ? 0 : nfixed == nerr ? 1 : 4;
}


#endif
