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
static int unshare_failed;

static void report_result(int repaired)
{
    nerr++;
    if (repaired) { printf("  [fixed]"); nfixed++; }
    printf("\n");
}

static void problem3(int fixable, const char *fmt, long a, long b, long c)
{
    printf("  ");
    printf(fmt, a, b, c);
    report_result(fix && fixable);
}

static void problem(int fixable, const char *fmt, long a, long b)
{
    problem3(fixable, fmt, a, b, 0);
}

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
            unshare_failed = 1;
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

/* Count ordinary names in every directory before choosing a parent.
 * Links from disconnected directories matter too. */
static long *parent, *refs, *subdirs, *queue;
static char *dtype, *seen, *dots;
static long ninodes;
static int new_lost_found;

static int dotname(char *name) { return !strcmp(name, ".") || !strcmp(name, ".."); }

static void find_parents(void)
{
    for (long d = 1; d < ninodes; d++) {
        if (dtype[d] != T_DIR) continue;
        long ino[27], e[DIRENT];
        iread(d, ino);
        for (long off = 0; off + DIRENT <= ino[I_SIZE]; off += DIRENT) {
            char name[NAMELEN + 1];
            readi(d, off, e, DIRENT);
            long n = DENT_INUM(e);
            if (n < 1 || n >= ninodes || !dtype[n]) continue;
            dent_name(e, name);
            if (dotname(name)) continue;
            refs[n]++;
            if (dtype[n] == T_DIR) parent[n] = refs[n] == 1 ? d : -1;
        }
    }
}

/* Write the name and size first, then publish the aligned inode word. */
static int ck_link(long dir, char *name, long inum)
{
    long off = dirlink_try(dir, name, 0);
    if (off < 0) return 0;
    bmap_flush();
    ck_sync();
    long e[WU];
    DENT_SET(e, inum);
    return writei_try(dir, off, e, WU);
}

static void missing_dot(long d, char *name, long target)
{
    int repaired = fix && target > 0 && ck_link(d, name, target);
    printf("  directory %ld has no \"%s\"", d, name);
    report_result(repaired);
}

static void check_tree(long root, int bitmap_ready)
{
    long tail = 0;
    queue[tail++] = root;
    seen[root] = 1;
    for (long head = 0; head < tail; head++) {
        long d = queue[head], ino[27], e[DIRENT], up = d == 1 ? 1 : parent[d];
        iread(d, ino);
        if (ino[I_SIZE] % DIRENT) {
            problem(1, "directory %ld has a partial entry at size %ld", d, ino[I_SIZE]);
            if (fix) { ino[I_SIZE] -= ino[I_SIZE] % DIRENT; iwrite(d, ino); }
        }
        int has_dot = 0, has_dotdot = 0;
        for (long off = 0; off + DIRENT <= ino[I_SIZE]; off += DIRENT) {
            char name[NAMELEN + 1];
            readi(d, off, e, DIRENT);
            long n = DENT_INUM(e);
            if (!n) continue;
            dent_name(e, name);
            if (n < 1 || n >= ninodes || !dtype[n]) {
                printf("  directory %ld: entry \"%s\" names a free or invalid inode %ld", d, name, n);
                nerr++;
                if (fix) {
                    DENT_SET(e, 0);
                    writei(d, off, e, WU);
                    printf("  [removed]");
                    nfixed++;
                }
                printf("\n");
                continue;
            }
            if (dotname(name)) {
                int dot = !strcmp(name, ".");
                long want = dot ? d : up;
                if (dot ? has_dot : has_dotdot) {
                    printf("  directory %ld has more than one \"%s\"", d, name);
                    report_result(0);
                } else if (want > 0 && n != want) {
                    if (dot) problem(1, "directory %ld: \".\" is %ld", d, n);
                    else problem3(1, "directory %ld: \"..\" is %ld, the parent is %ld", d, n, want);
                    if (fix) { DENT_SET(e, want); writei(d, off, e, WU); }
                }
                if (dot) has_dot = 1;
                else has_dotdot = 1;
                continue;
            }
            if (dtype[n] != T_DIR) continue;
            if (seen[n]) { problem(0, "directory %ld is reachable twice (again from %ld)", n, d); continue; }
            seen[n] = 1;
            subdirs[d]++;
            queue[tail++] = n;
        }
        if (bitmap_ready) {
            if (!has_dot) missing_dot(d, ".", d);
            if (!has_dotdot) missing_dot(d, "..", up);
        } else {
            dots[d] = has_dot + 2 * has_dotdot;
        }
    }
}

/* A root with no incoming name can be moved as a unit when every
 * descendant has just one incoming name, from within the subtree. */
static int orphan_tree(long root)
{
    long tail = 0;
    queue[tail++] = root;
    for (long head = 0; head < tail; head++) {
        long d = queue[head], ino[27], e[DIRENT];
        iread(d, ino);
        for (long off = 0; off + DIRENT <= ino[I_SIZE]; off += DIRENT) {
            char name[NAMELEN + 1];
            readi(d, off, e, DIRENT);
            long n = DENT_INUM(e);
            if (n < 1 || n >= ninodes || dtype[n] != T_DIR) continue;
            dent_name(e, name);
            if (dotname(name)) continue;
            if (seen[n] || parent[n] != d || tail == ninodes) return 0;
            queue[tail++] = n;
        }
    }
    return 1;
}

static long recovery_dir(void)
{
    long d = dirlookup(1, "lost+found"), ino[27];
    if (d) return seen[d] && parent[d] == 1 ? d : 0;
    d = ialloc_try(T_DIR);
    if (!d) return 0;
    iread(d, ino);
    ino[I_MODE] = 0700;
    ino[I_NLINK] = 1;
    iwrite(d, ino);
    if (!ck_link(d, ".", d) || !ck_link(d, "..", 1) || !ck_link(1, "lost+found", d)) {
        iread(d, ino);
        itrunc(d, ino);
        memset(ino, 0, sizeof ino);
        iwrite(d, ino);
        return 0;
    }
    dtype[d] = T_DIR;
    seen[d] = 1;
    refs[d] = 1;
    parent[d] = 1;
    subdirs[1]++;
    new_lost_found = 1;
    return d;
}

static int reconnect(long lf, long i, char *name)
{
    if (lf <= 0) return 0;
    snprintf(name, NAMELEN, "#%ld", i);
    for (long suffix = 1; suffix < ninodes && dirlookup(lf, name); suffix++)
        snprintf(name, NAMELEN, "#%ld.%ld", i, suffix);
    if (dirlookup(lf, name)) return 0;
    return ck_link(lf, name, i);
}

static int cmd_fsck(int repair)
{
    ninodes = sb[2];
    long nblocks = sb[1], data = sb[7];
    long *owner = calloc(nblocks, sizeof(long));
    refs = calloc(ninodes, sizeof(long));
    subdirs = calloc(ninodes, sizeof(long));
    parent = calloc(ninodes, sizeof(long));
    seen = calloc(ninodes, 1);
    dtype = calloc(ninodes, 1);
    dots = calloc(ninodes, 1);
    queue = malloc(ninodes * sizeof(long));
    long ino[27], used_inodes = 0, used_blocks = 0, i, k;
    dupino = calloc(ninodes, 1);
    walked = calloc(nblocks, 1);
    copy_next = data;
    fix = repair;
    int was_clean = sb[SB_STATE] == 1;
    printf("file system %s\n", was_clean ? "marked clean" : "not marked clean");
    if (fix && was_clean) { set_state(0); ck_sync(); }
    printf("phase 1: inodes and blocks\n");
    for (i = 1; i < ninodes; i++) {
        iread(i, ino);
        if (ino[0] == 0) continue;
        if (ino[0] != T_DIR && ino[0] != T_FILE && ino[0] != T_DEV && (ino[0] < 4 || ino[0] > 6)) {   /* 4 fifo, 5 symlink, 6 socket */
            problem(1, "inode %ld: bad type %ld (cleared)", i, ino[0]);
            if (fix) { memset(ino, 0, sizeof ino); iwrite(i, ino); }
            continue;
        }
        dtype[i] = (char)ino[I_TYPE];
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

    if (unshare_failed) return 4;   /* later repairs may edit directory data in place */

    printf("phase 2: directory tree\n");
    if (dtype[1] != T_DIR) { printf("  the root (inode 1) is not a directory; giving up\n"); return 4; }
    find_parents();
    check_tree(1, 0);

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
    if (lost) problem(1, "%ld blocks in use are marked free", lost, 0);
    if (leaked) problem(1, "%ld blocks marked in use belong to no file", leaked, 0);


    for (i = 1; i < ninodes; i++) {
        if (!seen[i]) continue;
        if (dots[i] % 2 == 0) missing_dot(i, ".", i);
        if (dots[i] < 2) missing_dot(i, "..", i == 1 ? 1 : parent[i]);
    }

    printf("phase 4: unreferenced inodes\n");
    long lf = 0;
    for (i = 2; fix && i < ninodes; i++) {
        if (dtype[i] != T_DIR || seen[i] || parent[i] || !orphan_tree(i)) continue;
        if (!lf) { lf = recovery_dir(); if (!lf) lf = -1; }
        char name[NAMELEN];
        if (!reconnect(lf, i, name)) continue;
        printf("  directory %ld is not in the tree  [moved to /lost+found/%s]\n", i, name);
        nerr++;
        nfixed++;
        refs[i]++;
        parent[i] = lf;
        subdirs[lf]++;
        check_tree(i, 1);
    }
    for (i = 2; i < ninodes; i++) {
        if (!dtype[i]) continue;
        if (dtype[i] == T_DIR) {
            if (!seen[i]) problem(0, "directory %ld is not in the tree", i, 0);
            continue;
        }
        if (refs[i]) continue;
        iread(i, ino);
        printf("  inode %ld (type %ld, %ld " UNITS ") is not in any directory", i, ino[0], ino[2]);
        nerr++;
        if (fix) {
            if (!lf) { lf = recovery_dir(); if (!lf) lf = -1; }
            char name[NAMELEN];
            if (reconnect(lf, i, name)) {
                refs[i]++;
                printf("  [moved to /lost+found/%s]", name);
                nfixed++;
            }
        }
        printf("\n");
    }

    printf("phase 5: link counts\n");
    for (i = 1; i < ninodes; i++) {
        iread(i, ino);
        if (ino[0] == 0) continue;
        long want = ino[0] == T_DIR ? (i == 1 ? 2 : 1) + subdirs[i] : refs[i];
        if (ino[0] == T_DIR && i != 1 && !seen[i]) continue;   /* reported above */
        if (ino[1] != want) {
            problem3(1, "inode %ld: link count %ld, should be %ld", i, ino[1], want);
            if (fix) { ino[1] = want; iwrite(i, ino); }
        }
    }

    used_inodes += new_lost_found;
    if (bm) {
        used_blocks = 0;
        for (long b = data; b < nblocks; b++) if (bm[b]) used_blocks++;
    }
    printf("%ld/%ld inodes, %ld/%ld data blocks in use; ", used_inodes, ninodes - 1,
           used_blocks, nblocks - data);
    if (!nerr) printf("clean\n");
    else printf("%d problem%s, %d fixed%s\n", nerr, nerr == 1 ? "" : "s", nfixed,
                !fix ? " (run with -y to repair)" : "");
    if (fix && nfixed == nerr) {
        bmap_flush();
        ck_sync();
        set_state(1);
        ck_sync();
        if (!was_clean) printf("marked clean\n");
    }
    else if (!fix && !nerr && sb[SB_STATE] != 1) printf("(not marked clean: -y marks it)\n");
    return !nerr ? 0 : nfixed == nerr ? 1 : 4;
}


#endif
