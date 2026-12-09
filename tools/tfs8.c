/* tfs8.c - tfs on the binary TFS, for trinix on binary machines
 * (riscv64): the same logical layout as trivm's TFS (docs/OS.md "Disk
 * layout") in bytes and the machine's 8-byte little-endian words, with
 * its own magic (docs/OS.md "the binary TFS"). The file system code is
 * tfscore.h, tfsck.h and tfsgrow.h compiled with TFS8, the same code
 * tfs.c compiles for trivm's TFS; this file has the raw I/O, mkfs8 and
 * the commands. Host only, linked into tfs.
 *
 *   block   4096 bytes, 512 words
 *   0       boot block (<sys/boot.h>, tfsboot.h): word 0 BOOT_MAGIC,
 *           word 6 the superblock's block, kernel slots A and B
 *   1..     slot A, then slot B: SLOT8 blocks each, the kernel's ELF
 *           file in words (the firmware loads it, os/boot/riscv64)
 *   super   superblock: magic "TFS9", nblocks, ninodes, inodestart,
 *           ninodeblocks, bmapstart, nbmap, datastart, state (1 clean)
 *   inodes  27 words (216 bytes) each, 18 to a block
 *   bitmap  one byte per block
 *   data    directories: 32-byte entries, an inode number (a word) and
 *           24 bytes of name
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#define TFS8 1

static FILE *img;

static void raw_read8(long b, unsigned char *d)
{
    if (fseek(img, b * 4096, SEEK_SET)) { fprintf(stderr, "tfs: seek\n"); exit(1); }
    size_t n = fread(d, 1, 4096, img);
    memset(d + n, 0, 4096 - n);
}

static void raw_write8(long b, unsigned char *d)
{
    if (fseek(img, b * 4096, SEEK_SET) || fwrite(d, 1, 4096, img) != 4096) {
        fprintf(stderr, "tfs: write\n");
        exit(1);
    }
}

#include "tfscore.h"
static void ck_sync(void)
{
    if (fflush(img)) die("flush failed", 0);
#ifdef _WIN32
    if (_commit(_fileno(img))) die("sync failed", 0);
#else
    if (fsync(fileno(img))) die("sync failed", 0);
#endif
}

#include "tfsck.h"
#include "tfsgrow.h"
#include "tfsexport.h"

#define SLOT8 128                      /* blocks per kernel slot: 512 KiB, twice today's kernel */

/* the kernel for a slot: an ELF64 file, its bytes in little-endian
 * words (hdr[1] entry, hdr[2] the lowest load address, hdr[3] words) */
static long *read_kernel(const char *path, long *hdr)
{
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open", path);
    fseek(f, 0, SEEK_END);
    long size = ftell(f), words = (size + 7) / 8;
    fseek(f, 0, SEEK_SET);
    unsigned char *b = calloc(words * 8 + 8, 1);
    long *k = calloc(words + BW, sizeof(long));
    if (!b || !k) die("out of memory for", path);
    if (fread(b, 1, size, f) != (size_t)size) die("read", path);
    fclose(f);
    if (size < 64 || memcmp(b, "\177ELF", 4) || b[4] != 2 ||
        !(b[18] + 256 * b[19] == 243 || b[18] + 256 * b[19] == 62))   /* EM_RISCV or EM_X86_64 */
        die("not a kernel ELF executable (riscv64 or x86-64)", path);
    for (long i = 0; i < words; i++) {
        unsigned long v = 0;
        for (int j = 7; j >= 0; j--) v = v * 256 + b[i * 8 + j];
        k[i] = (long)v;
    }
    unsigned long e = 0, lo = ~0UL;
    for (int j = 7; j >= 0; j--) e = e * 256 + b[24 + j];
    long phoff = 0, phn = b[56] + 256 * b[57], phsz = b[54] + 256 * b[55];
    for (int j = 7; j >= 0; j--) phoff = phoff * 256 + b[32 + j];
    for (long i = 0; i < phn && phoff + (i + 1) * phsz <= size; i++) {
        unsigned char *p = b + phoff + i * phsz;
        unsigned long pa = 0;
        if (p[0] != 1 || p[1] || p[2] || p[3]) continue;          /* PT_LOAD */
        for (int j = 7; j >= 0; j--) pa = pa * 256 + p[24 + j];
        if (pa < lo) lo = pa;
    }
    memset(hdr, 0, 8 * sizeof(long));
    hdr[1] = (long)e;
    hdr[2] = lo == ~0UL ? 0 : (long)lo;
    hdr[3] = words;
    free(b);
    return k;
}

static void put8(const char *host, const char *path);
static void cmd_put(const char *host, const char *path, int raw) { (void)raw; put8(host, path); }

#include "tfsboot.h"

int tfs8_is(const char *path);
int tfs8_main(int argc, char **argv);

static void mkfs8(const char *path, long nblocks, long ninodes, const char *kpath)
{
    long w[BW], t[BT], boot[BW];
    long nib = (ninodes + IPB - 1) / IPB, nbmap = (nblocks + BT - 1) / BT, super = 1 + 2 * SLOT8;
    if (!(img = fopen(path, "w+b"))) die("cannot create", path);
    memset(w, 0, sizeof w);
    for (long b = 0; b < nblocks; b++) bwrite(b, w);
    bb_new(boot, SLOT8, super);                    /* slots A and B, empty */
    bwrite(0, boot);
    memset(sb, 0, sizeof sb);
    sb[0] = FS_MAGIC;
    sb[1] = nblocks;
    sb[2] = nib * IPB;
    sb[3] = super + 1;
    sb[4] = nib;
    sb[5] = sb[3] + nib;
    sb[6] = nbmap;
    sb[7] = sb[5] + nbmap;
    sb[8] = 1;                                     /* clean */
    if (sb[7] + 16 >= nblocks) die("disk too small", 0);
    sbno = super;
    memset(w, 0, sizeof w);
    memcpy(w, sb, sizeof sb);
    bwrite(super, w);
    for (long bb = 0; bb < nbmap; bb++) {
        for (long i = 0; i < BT; i++) t[i] = bb * BT + i < sb[7];
        twrite(sb[5] + bb, t);
    }
    long root[27];
    memset(root, 0, sizeof root);
    root[I_TYPE] = T_DIR;
    root[I_NLINK] = 2;
    root[I_MODE] = 0755;
    root[I_MTIME] = tfs_now();
    iwrite(1, root);
    dirlink(1, ".", 1);
    dirlink(1, "..", 1);
    if (kpath) {                                   /* the first kernel: slot A, good */
        long hdr[8], *k = read_kernel(kpath, hdr);
        slot_write(boot, 0, k, hdr, SLOT_GOOD);
        bb_activate(boot, 0);
        bwrite(0, boot);
        free(k);
    }
}

/* put: the host file's bytes as they are, one a unit */
static void put8(const char *host, const char *path)
{
    FILE *f = fopen(host, "rb");
    if (!f) die("cannot open", host);
    fseek(f, 0, SEEK_END);
    long size = ftell(f), ino[27], inum;
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(size + 1);
    long *data = malloc((size + 1) * sizeof(long));
    if (!buf || !data) die("out of memory for", host);
    if (fread(buf, 1, size, f) != (size_t)size) die("read", host);
    fclose(f);
    for (long i = 0; i < size; i++) data[i] = buf[i];
    char last[256];
    long dir = nameiparent(path, last);
    if ((inum = dirlookup(dir, last))) {
        iread(inum, ino);
        if (ino[I_TYPE] != T_FILE) die("exists and is not a file", path);
        itrunc(inum, ino);
    } else {
        inum = ialloc(T_FILE);
        iread(inum, ino);
        ino[I_NLINK] = 1;
        iwrite(inum, ino);
        dirlink(dir, last, inum);
    }
    writei(inum, 0, data, size);
    iread(inum, ino);
    ino[I_MTIME] = tfs_now();
    if (size >= 4 && !memcmp(buf, "\177ELF", 4)) ino[I_MODE] = 0755;     /* a program */
    iwrite(inum, ino);
    free(buf);
    free(data);
}

/* is IMG a binary TFS? Its first word, read as little-endian bytes */
int tfs8_is(const char *path)
{
    unsigned char d[8];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(d, 1, 8, f) == 8;
    fclose(f);
    unsigned long v = 0;
    for (int k = 7; k >= 0; k--) v = v << 8 | d[k];
    return ok && v == BOOT_MAGIC;
}

static long found(const char *path)
{
    long inum = namei(path);
    if (!inum) die("not found", path);
    return inum;
}

/* the commands on a binary image (tfs.c's usage) */
int tfs8_main(int argc, char **argv)
{
    char *cmd = argv[1], last[256];
    long ino[27], inum;
    if (!strcmp(cmd, "mkfs8")) {
        if (argc != 5 && argc != 6) die("usage: tfs mkfs8 IMG NBLOCKS NINODES [KERNEL.elf]", 0);
        mkfs8(argv[2], atol(argv[3]), atol(argv[4]), argc == 6 ? argv[5] : 0);
        bmap_flush();
        fclose(img);
        return 0;
    }
    if (!(img = fopen(argv[2], "r+b"))) die("cannot open", argv[2]);
    load_sb();
    if (!strcmp(cmd, "kernel") && (argc == 4 || argc == 5)) put_kernel(argv[3], argc == 5 ? argv[4] : 0);
    else if (!strcmp(cmd, "boot") && argc == 3) show_boot();
    else if (!strcmp(cmd, "boot") && argc == 5) set_boot(argv[3], argv[4]);
    else if (!strcmp(cmd, "symlink") && argc == 5) make_symlink(argv[3], argv[4]);
    else if (!strcmp(cmd, "cleartree") && argc == 4 && (!strcmp(argv[3], "A") || !strcmp(argv[3], "B"))) {
        long sys = dirlookup(1, "system"), t = sys ? dirlookup(sys, argv[3]) : 0;   /* tfs cleartree IMG A|B */
        if (!t) die("no such base tree", argv[3]);
        clear_dir(t, sys);
    }
    else if (!strcmp(cmd, "export") && argc == 5) cmd_export(argv[3], argv[4]);
    else if (!strcmp(cmd, "mkdir") && argc == 4) {
        long dir = nameiparent(argv[3], last);
        if (!dirlookup(dir, last)) make_dir(dir, last);
    } else if (!strcmp(cmd, "mknod") && argc == 6) {
        long dir = nameiparent(argv[3], last);
        if (!(inum = dirlookup(dir, last))) {
            inum = ialloc(T_DEV);
            dirlink(dir, last, inum);
        }
        iread(inum, ino);
        ino[I_NLINK] = 1;
        ino[I_RDEV] = atol(argv[4]) * 81 + atol(argv[5]);
        iwrite(inum, ino);
    } else if ((!strcmp(cmd, "put") || !strcmp(cmd, "putb")) && argc == 5) put8(argv[3], argv[4]);
    else if ((!strcmp(cmd, "chmod") && argc == 5) || (!strcmp(cmd, "chown") && argc == 6)) {
        inum = found(argv[argc - 1]);
        iread(inum, ino);
        if (argc == 5) ino[I_MODE] = strtol(argv[3], 0, 8);
        else { ino[I_UID] = atol(argv[3]); ino[I_GID] = atol(argv[4]); }
        iwrite(inum, ino);
    } else if ((!strcmp(cmd, "cat") && argc == 4) || (!strcmp(cmd, "getb") && argc == 5)) {
        inum = found(argv[3]);
        iread(inum, ino);
        long *d = malloc((ino[I_SIZE] + 1) * sizeof(long));
        readi(inum, 0, d, ino[I_SIZE]);
        FILE *o = argc == 5 ? fopen(argv[4], "wb") : stdout;
        if (!o) die("cannot write", argv[4]);
        for (long i = 0; i < ino[I_SIZE]; i++) putc((int)d[i], o);
        if (o != stdout) fclose(o);
        free(d);
    } else if (!strcmp(cmd, "ls") && argc == 4) {
        long e[DIRENT], ci[27];
        inum = found(argv[3]);
        iread(inum, ino);
        for (long off = 0; off < ino[I_SIZE]; off += DIRENT) {
            char name[NAMELEN + 1];
            long n;
            int k;
            readi(inum, off, e, DIRENT);
            if (!(n = DENT_INUM(e))) continue;
            for (k = 0; k < NAMELEN && e[WU + k]; k++) name[k] = (char)e[WU + k];
            name[k] = 0;
            iread(n, ci);
            printf("%5ld %d %7ld  %s\n", n, (int)ci[I_TYPE], ci[I_SIZE], name);
        }
    } else if (!strcmp(cmd, "fsck") && (argc == 3 || (argc == 4 && (!strcmp(argv[3], "-y") || !strcmp(argv[3], "-p"))))) {
        int r = cmd_fsck(argc == 4);
        bmap_flush();
        fclose(img);
        return r;
    } else if (!strcmp(cmd, "grow") && (argc == 4 || argc == 5)) cmd_grow(atol(argv[3]), argc == 5 ? atol(argv[4]) : 0);
    else die("bad command or arguments for a binary image", cmd);
    bmap_flush();
    fclose(img);
    return 0;
}
