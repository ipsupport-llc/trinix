/* tfscore.h - the TFS file system code shared by tfs (the host tool)
 * and fsck (inside trinix): cached block I/O, the bitmap, inodes, files,
 * directories; the checker is tfsck.h, included after this file.
 * It is written in the C subset trc compiles. Layout: docs/OS.md.
 *
 * Two layouts of the same file system, chosen when compiling: trivm's
 * TFS (the default: 2187-tryte blocks, a unit is a tryte, a word 3 of
 * them) and, with TFS8 defined, the binary TFS of riscv64 (4096-byte
 * blocks, a unit is a byte, a word 8 of them, little-endian). The code
 * below sees blocks as BW words (bread) or BT units (tread); files and
 * directory entries are units, block pointers and inodes words. The
 * includer provides one block's raw I/O:
 *   trivm: static void raw_read(long b, long *w);    BW words
 *          static void raw_write(long b, long *w);
 *   TFS8:  static void raw_read8(long b, unsigned char *d);   BT bytes
 *          static void raw_write8(long b, unsigned char *d);
 * tfs builds both: tfs.c with trivm's layout, tfs8.c with TFS8. */
#ifndef TFSCORE_H
#define TFSCORE_H
#ifdef __trinix__
#include <sys/boot.h>
#else
#include "../os/include/sys/boot.h"
#endif

/* the time stamped on what tfs writes: $SOURCE_DATE_EPOCH when set, so
 * a release's images are the same from build to build */
static long tfs_now(void)
{
    char *e = getenv("SOURCE_DATE_EPOCH");
    return e && *e ? atol(e) : (long)time(NULL);
}

#ifdef TFS8
#define BW 512                 /* words per block */
#define BT 4096                /* bytes per block */
#define WU 8                   /* units (bytes) per word */
#define IPB 18                 /* inodes per block */
#define DIRENT 264             /* units per directory entry: an inode number, the name (33 words) */
#define FS_MAGIC 0x39534654L   /* "TFS9" (the kernel's riscv64 machine.h); TFS8 had names of 23 */
#define UNITS "bytes"
#else
#define BW 729                 /* words per block */
#define BT 2187                /* trytes per block */
#define WU 3                   /* units (trytes) per word */
#define IPB 27                 /* inodes per block */
#define DIRENT 261             /* 87 words: an inode number, 258 of name */
#define FS_MAGIC 1594325L      /* the third layout: names of 255 (1594324 had 23) */
#define UNITS "trytes"
#endif
#define BOOT_MAGIC 4782969L
/* inode words (27): attributes, then NDIRECT direct block pointers, then
 * a single, a double and a triple indirect one */
#define I_TYPE  0
#define I_NLINK 1
#define I_SIZE  2
#define I_MODE  3
#define I_UID   4
#define I_GID   5
#define I_MTIME 6
#define I_RDEV  7              /* a device: major * 81 + minor */
#define I_ADDR  8
#define NDIRECT 16
#define I_IND   24             /* + level - 1 */
#define NLEVELS 3
#define NAMELEN (DIRENT - WU)  /* a name of up to NAMEMAX, its NUL, padded to a word */
#define NAMEMAX 255
#define TFS_PATH 1024          /* PATH_MAX: a path, a link's target, with the NUL */
#define SB_STATE 8             /* superblock word: 1 = clean */

static long sb[9];             /* superblock words */
static long sbno;              /* its block */

static void die(const char *m, const char *a)
{
    fprintf(stderr, "tfs: %s%s%s\n", m, a ? ": " : "", a ? a : "");
    exit(1);
}


/* ---- blocks as words / units ---- */

#ifdef TFS8
/* a word is 8 bytes, the low one first */
static long u2w(long *u)
{
    unsigned long v = 0;
    for (int k = WU - 1; k >= 0; k--) v = v << 8 | (unsigned long)(u[k] & 255);
    return (long)v;
}

static void w2u(long v, long *u)
{
    for (int k = 0; k < WU; k++) u[k] = (long)((unsigned long)v >> (8 * k) & 255);
}

static void raw_read(long b, long *w)
{
    unsigned char d[BT];
    raw_read8(b, d);
    for (int i = 0; i < BW; i++) {
        unsigned long v = 0;
        for (int k = WU - 1; k >= 0; k--) v = v << 8 | d[WU * i + k];
        w[i] = (long)v;
    }
}

static void raw_write(long b, long *w)
{
    unsigned char d[BT];
    for (int i = 0; i < BW; i++)
        for (int k = 0; k < WU; k++) d[WU * i + k] = (unsigned char)((unsigned long)w[i] >> (8 * k));
    raw_write8(b, d);
}
#endif

/* decoded blocks, cached: inode and directory scans read the same
 * blocks again and again, and decoding BCT costs 27 divisions a word
 * (bwrite keeps cached copies current) */
#define BCACHE 64
static long bc_blk[BCACHE];
static long bc_data[BCACHE][BW];
static int bc_next, bc_init;

static void bread(long b, long *w)
{
    if (!bc_init) { for (int i = 0; i < BCACHE; i++) bc_blk[i] = -1; bc_init = 1; }
    for (int i = 0; i < BCACHE; i++)
        if (bc_blk[i] == b) { memcpy(w, bc_data[i], sizeof bc_data[i]); return; }
    raw_read(b, w);
    bc_blk[bc_next] = b;
    memcpy(bc_data[bc_next], w, sizeof bc_data[bc_next]);
    bc_next = (bc_next + 1) % BCACHE;
}

static void bwrite(long b, long *w)
{
    for (int i = 0; i < BCACHE; i++) if (bc_blk[i] == b) memcpy(bc_data[i], w, sizeof bc_data[i]);
    raw_write(b, w);
}

#ifdef TFS8
static void w2t(long *w, long *t) { for (int i = 0; i < BW; i++) w2u(w[i], t + WU * i); }
static void t2w(long *t, long *w) { for (int i = 0; i < BW; i++) w[i] = u2w(t + WU * i); }

/* the i-th unit of a word array (a kernel image, tfsboot.h) */
static long unit_at(long *w, long i)
{
    long u[WU];
    w2u(w[i / WU], u);
    return u[i % WU];
}

/* a directory entry's inode number: its first word */
#define DENT_INUM(e) u2w(e)
#define DENT_SET(e, n) w2u(n, e)
#else
static void w2t(long *w, long *t)
{
    for (int i = 0; i < BW; i++) {
        long v = w[i], t0 = bal(v, P9V), r = (v - t0) / P9V, t1 = bal(r, P9V);
        t[3 * i] = t0;
        t[3 * i + 1] = t1;
        t[3 * i + 2] = bal((r - t1) / P9V, P9V);
    }
}

static void t2w(long *t, long *w)
{
    for (int i = 0; i < BW; i++) w[i] = t[3 * i] + t[3 * i + 1] * P9V + t[3 * i + 2] * P9V * P9V;
}

/* the i-th unit of a word array (a kernel image, tfsboot.h) */
static long unit_at(long *w, long i)
{
    long v = w[i / 3], t0 = bal(v, P9V), r = (v - t0) / P9V, t1 = bal(r, P9V);
    return i % 3 == 0 ? t0 : i % 3 == 1 ? t1 : bal((r - t1) / P9V, P9V);
}

#define DENT_INUM(e) (e[0] + e[1] * P9V + e[2] * P9V * P9V)
#define DENT_SET(e, n) (e[0] = bal(n, P9V), e[1] = bal((n - e[0]) / P9V, P9V), e[2] = bal(((n - e[0]) / P9V - e[1]) / P9V, P9V))
#endif

static void tread(long b, long *t) { long w[BW]; bread(b, w); w2t(w, t); }
static void twrite(long b, long *t) { long w[BW]; t2w(t, w); bwrite(b, w); }

/* ---- allocation ---- */

/* the block bitmap is kept in memory while tfs runs (bmap_flush
 * writes back the changed blocks), with a hint where free blocks start */
static long *bm;               /* one unit per block */
static char *bm_dirty;         /* per bitmap block */
static long bm_hint;

static void bmap_load(void)
{
    if (bm) return;
    bm = malloc(sb[6] * BT * sizeof(long));
    bm_dirty = calloc(sb[6], 1);
    for (long bb = 0; bb < sb[6]; bb++) tread(sb[5] + bb, bm + bb * BT);
    bm_hint = sb[7];
}

static void bmap_flush(void)
{
    if (!bm) return;
    for (long bb = 0; bb < sb[6]; bb++)
        if (bm_dirty[bb]) { twrite(sb[5] + bb, bm + bb * BT); bm_dirty[bb] = 0; }
}

static long balloc(void)
{
    bmap_load();
    for (long b = bm_hint < sb[7] ? sb[7] : bm_hint; b < sb[1]; b++) {
        if (bm[b] == 0) {
            bm[b] = 1;
            bm_dirty[b / BT] = 1;
            bm_hint = b + 1;
            long z[BW];
            memset(z, 0, sizeof z);
            bwrite(b, z);
            return b;
        }
    }
    return 0;
}

static void bfree(long b)
{
    bmap_load();
    bm[b] = 0;
    bm_dirty[b / BT] = 1;
    if (b < bm_hint) bm_hint = b;
}

/* ---- inodes ---- */

enum { T_DIR = 1, T_FILE = 2, T_DEV = 3, T_SYMLINK = 5 };

static void iread(long inum, long *ino)
{
    long w[BW];
    bread(sb[3] + inum / IPB, w);
    memcpy(ino, w + (inum % IPB) * 27, 27 * sizeof(long));
}

static void iwrite(long inum, long *ino)
{
    long w[BW];
    bread(sb[3] + inum / IPB, w);
    memcpy(w + (inum % IPB) * 27, ino, 27 * sizeof(long));
    bwrite(sb[3] + inum / IPB, w);
}

static long ialloc_try(int type)
{
    long ino[27];
    for (long i = 1; i < sb[2]; i++) {
        iread(i, ino);
        if (ino[0] == 0) {
            memset(ino, 0, sizeof ino);
            ino[0] = type;
            ino[I_MODE] = type == T_DIR ? 0755 : type == T_DEV ? 0666 : 0644;
            ino[I_MTIME] = tfs_now();
            iwrite(i, ino);
            return i;
        }
    }
    return 0;
}

static long ialloc(int type)
{
    long i = ialloc_try(type);
    if (!i) die("out of inodes", 0);
    return i;
}

/* ---- block trees ----
 * File block n is direct (n < NDIRECT) or under the indirect pointer of
 * a level: 1 covers BW blocks, 2 BW^2, 3 BW^3 (as the kernel's fs.c). */

static long span(int level)
{
    long s = 1;
    while (level-- > 0) s *= BW;
    return s;
}

#define MAXBLOCKS (NDIRECT + BW + span(2) + span(3))

/* file block n -> disk block, allocating when asked */
static long bmap(long inum, long *ino, long n, int alloc)
{
    long *slot;
    int level = 0;
    if (n < NDIRECT) slot = &ino[I_ADDR + n];
    else {
        n -= NDIRECT;
        for (level = 1; level <= NLEVELS && n >= span(level); level++) n -= span(level);
        if (level > NLEVELS) return 0;
        slot = &ino[I_IND + level - 1];
    }
    if (!*slot) {
        if (!alloc) return 0;
        if (!(*slot = balloc())) return 0;
        iwrite(inum, ino);
    }
    long b = *slot, w[BW];
    for (; level > 0; level--) {
        if (b < sb[7] || b >= sb[1]) return 0;
        long i = n / span(level - 1);
        n %= span(level - 1);
        bread(b, w);
        if (!w[i]) {
            if (!alloc) return 0;
            if (!(w[i] = balloc())) return 0;
            bwrite(b, w);
        }
        b = w[i];
    }
    return b >= sb[7] && b < sb[1] ? b : 0;
}

static void free_tree(long b, int level)
{
    if (level > 0) {
        long w[BW];
        bread(b, w);
        for (int i = 0; i < BW; i++) if (w[i]) free_tree(w[i], level - 1);
    }
    bfree(b);
}

static void itrunc(long inum, long *ino)
{
    if (ino[I_TYPE] != T_DEV) {
        for (int i = 0; i < NDIRECT; i++) if (ino[I_ADDR + i]) { bfree(ino[I_ADDR + i]); ino[I_ADDR + i] = 0; }
        for (int l = 1; l <= NLEVELS; l++)
            if (ino[I_IND + l - 1]) { free_tree(ino[I_IND + l - 1], l); ino[I_IND + l - 1] = 0; }
    }
    ino[I_SIZE] = 0;
    iwrite(inum, ino);
}

static int writei_try(long inum, long off, long *src, long n)
{
    long ino[27], t[BT];
    iread(inum, ino);
    for (long done = 0; done < n;) {
        long b = bmap(inum, ino, (off + done) / BT, 1);
        if (!b) return 0;
        long o = (off + done) % BT, k = BT - o;
        if (k > n - done) k = n - done;
        if (k < BT) tread(b, t);              /* a whole block needs no read */
        memcpy(t + o, src + done, k * sizeof(long));
        twrite(b, t);
        done += k;
        iread(inum, ino);
    }
    if (off + n > ino[2]) { ino[2] = off + n; iwrite(inum, ino); }
    return 1;
}

static void writei(long inum, long off, long *src, long n)
{
    if (!writei_try(inum, off, src, n)) die("disk full", 0);
}

static long readi(long inum, long off, long *dst, long n)
{
    long ino[27], t[BT];
    iread(inum, ino);
    if (off >= ino[2]) return 0;
    if (off + n > ino[2]) n = ino[2] - off;
    for (long done = 0; done < n;) {
        long b = bmap(inum, ino, (off + done) / BT, 0);
        long o = (off + done) % BT, k = BT - o;
        if (k > n - done) k = n - done;
        if (b) tread(b, t); else memset(t, 0, sizeof t);
        memcpy(dst + done, t + o, k * sizeof(long));
        done += k;
    }
    return n;
}

/* ---- directories ---- */

static long dirlookup(long dir, const char *name)
{
    long ino[27], e[DIRENT];
    iread(dir, ino);
    for (long off = 0; off < ino[2]; off += DIRENT) {
        readi(dir, off, e, DIRENT);
        long inum = DENT_INUM(e);
        if (!inum) continue;
        int k = 0;
        while (k < NAMELEN && name[k] && e[WU + k] == (unsigned char)name[k]) k++;
        if (k < NAMELEN && !name[k] && e[WU + k] == 0) return inum;
        if (k == NAMELEN - 1 && !name[k]) return inum;
    }
    return 0;
}

static long dirlink_try(long dir, const char *name, long inum)
{
    long ino[27], e[DIRENT], off;
    if (strlen(name) > NAMEMAX) die("name too long", name);
    iread(dir, ino);
    for (off = 0; off < ino[2]; off += DIRENT) {
        readi(dir, off, e, DIRENT);
        if (!DENT_INUM(e)) break;
    }
    memset(e, 0, sizeof e);
    DENT_SET(e, inum);
    for (int k = 0; name[k]; k++) e[WU + k] = (unsigned char)name[k];
    if (!writei_try(dir, off, e, DIRENT)) return -1;
    return off;
}

static void dirlink(long dir, const char *name, long inum)
{
    if (dirlink_try(dir, name, inum) < 0) die("disk full", 0);
}

/* ---- paths, as the kernel resolves them: symbolic links are followed,
 * and /usr is the base tree of the active kernel slot (/system/A or
 * /system/B, the boot block's BB_TREE; docs/OS.md "The base: trees A
 * and B"). $TFS_TREE=A|B picks a tree instead (an update writes the
 * idle one). A disk without /system has a plain /usr. ---- */

static long tree_ino;                  /* /usr's tree once found (0: look again) */

static long usr_tree(void)
{
    if (tree_ino > 0) return tree_ino;
    long w[BW], t;
    const char *e = getenv("TFS_TREE");
    bread(0, w);
    t = e && (e[0] == 'A' || e[0] == 'B') && !e[1] ? e[0] - 'A' : w[BB_VER] == BB_VERSION ? w[BB_TREE + (w[BB_ACTIVE] == 1)] : 0;
    long sys = dirlookup(1, "system");
    tree_ino = sys ? dirlookup(sys, t == 1 ? "B" : "A") : 0;
    return tree_ino;
}

static long walk(long dir, const char *path, int depth);

/* one step from dir by name: /usr's alias, then a link's target */
static long step(long dir, const char *name, int depth)
{
    long ino[27], inum;
    if (dir == 1 && !strcmp(name, "usr") && usr_tree()) return usr_tree();
    if (dir == usr_tree() && !strcmp(name, "..")) return 1;
    inum = dirlookup(dir, name);
    if (!inum) return 0;
    iread(inum, ino);
    if (ino[I_TYPE] != T_SYMLINK) return inum;
    if (depth >= 8 || ino[I_SIZE] <= 0 || ino[I_SIZE] >= TFS_PATH) die("bad symbolic link", name);
    long t[TFS_PATH];
    char buf[TFS_PATH];
    readi(inum, 0, t, ino[I_SIZE]);
    for (long i = 0; i < ino[I_SIZE]; i++) buf[i] = (char)t[i];
    buf[ino[I_SIZE]] = 0;
    return walk(buf[0] == '/' ? 1 : dir, buf, depth + 1);
}

/* the inode at path from dir (links followed), or 0 */
static long walk(long dir, const char *path, int depth)
{
    char name[256];
    while (dir && *path) {
        long n = 0;
        while (*path == '/') path++;
        while (*path && *path != '/' && n < 255) name[n++] = *path++;
        name[n] = 0;
        if (n) dir = step(dir, name, depth);
    }
    return dir;
}

/* walk to the parent of path; returns parent inum, copies last name */
static long nameiparent(const char *path, char *last)
{
    char buf[TFS_PATH];
    if (path[0] != '/') die("path must be absolute", path);
    if (strlen(path) >= sizeof buf) die("path too long", path);
    snprintf(buf, sizeof buf, "%s", path);
    char *slash = strrchr(buf, '/');
    strcpy(last, slash + 1);
    *slash = 0;
    long cur = walk(1, *buf ? buf : "/", 0);
    if (!cur) die("no such directory", path);
    return cur;
}

static long namei(const char *path)
{
    char last[256];
    if (!strcmp(path, "/")) return 1;
    long dir = nameiparent(path, last);
    return step(dir, last, 0);
}

/* empty the directory dir (parent: its ..): every file and directory
 * below it freed, as an update clears the idle base tree before writing
 * it (host only; nothing below may be open) */
static void clear_dir(long dir, long parent)
{
    long ino[27], e[DIRENT];
    iread(dir, ino);
    for (long off = 0; off < ino[I_SIZE]; off += DIRENT) {
        readi(dir, off, e, DIRENT);
        long c = DENT_INUM(e), ci[27];
        if (!c || (e[WU] == '.' && (e[WU + 1] == 0 || (e[WU + 1] == '.' && e[WU + 2] == 0)))) continue;
        iread(c, ci);
        if (ci[I_TYPE] == T_DIR) clear_dir(c, dir);
        iread(c, ci);
        if (--ci[I_NLINK] > 0 && ci[I_TYPE] != T_DIR) { iwrite(c, ci); continue; }
        itrunc(c, ci);
        memset(ci, 0, sizeof ci);
        iwrite(c, ci);
    }
    iread(dir, ino);
    itrunc(dir, ino);
    dirlink(dir, ".", dir);
    dirlink(dir, "..", parent);
    iread(dir, ino);
    ino[I_NLINK] = 1;                              /* tfs's count: 1 + its subdirectories */
    iwrite(dir, ino);
}

/* a symbolic link at path to target */
static void make_symlink(const char *target, const char *path)
{
    char last[256];
    long dir = nameiparent(path, last), ino[27], t[TFS_PATH], n = (long)strlen(target);
    if (n <= 0 || n >= TFS_PATH) die("link target too long", target);
    if (dirlookup(dir, last)) return;              /* there already */
    long inum = ialloc(T_SYMLINK);
    for (long i = 0; i < n; i++) t[i] = (unsigned char)target[i];
    iread(inum, ino);
    ino[I_NLINK] = 1;
    ino[I_MODE] = 0777;
    iwrite(inum, ino);
    writei(inum, 0, t, n);
    dirlink(dir, last, inum);
}

static void make_dir(long parent, const char *name)
{
    long d = ialloc(T_DIR), ino[27];
    dirlink(d, ".", d);
    dirlink(d, "..", parent);
    iread(d, ino);
    ino[1] = 1;
    iwrite(d, ino);
    dirlink(parent, name, d);
    iread(parent, ino);
    ino[1]++;
    iwrite(parent, ino);
}

static void load_sb(void)
{
    long w[BW];
    bread(0, w);
    if (w[0] != BOOT_MAGIC) die("not a trinix disk", 0);
    sbno = w[6];
    bread(w[6], w);
    if (w[0] != FS_MAGIC) die("bad superblock", 0);
    memcpy(sb, w, sizeof sb);
}

/* mark the file system clean (1) or not (0) */
static void set_state(long clean)
{
    long w[BW];
    bread(sbno, w);
    w[SB_STATE] = clean;
    bwrite(sbno, w);
    sb[SB_STATE] = clean;
}

#endif
