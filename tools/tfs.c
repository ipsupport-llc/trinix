/* tfs.c - host tool for TFS disk images (layout: docs/OS.md).
 *
 *   tfs mkfs   IMG NBLOCKS NINODES KERNEL.trx [old]
 *                                      (old: the first boot-block format,
 *                                      one kernel; for testing upgrade)
 *   tfs kernel IMG KERNEL.trx [MAP]    install a kernel into the other
 *                                      slot, on trial (tfsboot.h)
 *   tfs boot   IMG [active A|B | tries N]   show or change the slots
 *   tfs symlink IMG TARGET /path       a symbolic link
 *   tfs cleartree IMG A|B              empty the base tree /system/A or B
 *   tfs export IMG /DIR HOSTDIR        what is below /DIR into HOSTDIR, in
 *                                      the byte view, and a line each
 *                                      (type, mode, owner, size) on stdout
 *                                      (tfsexport.h; also on a binary TFS)
 *   (paths follow links, and /usr is the active slot's base tree,
 *   /system/A or B; $TFS_TREE=A|B picks one: an update writes it, and
 *   tfs kernel then binds the new slot to it)
 *   tfs upgrade IMG                    an old disk gets slots A and B
 *   tfs mkdir  IMG /path
 *   tfs mknod  IMG /path MAJOR MINOR
 *   tfs put    IMG HOSTFILE /path      text: UTF-8 -> codepoints,
 *                                      TRX, TOB3 objects, TLIB, TLM1
 *                                      models (nn/trilm): words
 *   tfs putb   IMG HOSTFILE /path      bytes as they are, one per tryte
 *   tfs getb   IMG /path HOSTFILE      back: trytes 0..255 -> bytes
 *   tfs cat    IMG /path               print a text file (UTF-8)
 *   tfs ls     IMG /path
 *   tfs chmod  IMG OCTAL /path
 *   tfs chown  IMG UID GID /path
 *   tfs fsck   IMG [-y|-p]          check the file system (tfsck.h);
 *                                      -y or -p repairs it
 *   tfs grow   IMG NBLOCKS [NINODES] a bigger disk (more inodes), the files kept
 *   tfs mkfs8  IMG NBLOCKS NINODES [KERNEL.elf]   a binary TFS (riscv64,
 *                                      tfs8.c): 4096-byte blocks, kernel
 *                                      slots A and B; on such an image
 *                                      kernel, boot, export, mkdir, mknod, put
 *                                      (bytes as they are), chmod, chown,
 *                                      cat, getb, ls, fsck and grow work
 *
 * Host-only tool: it is not part of the self-hosted toolchain.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wio.h"
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif


static FILE *img;

static void raw_read(long b, long *w)
{
    if (fseek(img, b * 729 * 8, SEEK_SET)) { fprintf(stderr, "tfs: seek\n"); exit(1); }
    for (int i = 0; i < 729; i++) if (!get_word(img, &w[i])) w[i] = 0;
}

static void raw_write(long b, long *w)
{
    if (fseek(img, b * 729 * 8, SEEK_SET)) { fprintf(stderr, "tfs: seek\n"); exit(1); }
    for (int i = 0; i < 729; i++) put_word(img, w[i]);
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

static long *read_trx(const char *path, long *hdr)
{
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open", path);
    for (int i = 0; i < 8; i++) if (!get_word(f, &hdr[i])) die("short TRX", path);
    if (hdr[0] != BOOT_MAGIC) die("not a TRX file", path);
    long n = hdr[3] + hdr[5];
    long *w = calloc(n + BW, sizeof(long));
    for (long i = 0; i < n; i++) if (!get_word(f, &w[i])) die("short TRX", path);
    fclose(f);
    return w;
}

/* the kernel for a slot: a raw-linked TRX */
static long *read_kernel(const char *path, long *hdr)
{
    long *k = read_trx(path, hdr);
    if (!hdr[7]) die("kernel must be linked raw (tld -r)", path);
    return k;
}

#include "tfsgrow.h"
#include "tfsboot.h"

int tfs8_is(const char *path);         /* tfs8.c: the binary TFS */
int tfs8_main(int argc, char **argv);

static void cmd_mkfs(const char *path, long nblocks, long ninodes, const char *kpath, int old)
{
    img = fopen(path, "w+b");
    if (!img) die("cannot create", path);
    long z[BW];
    memset(z, 0, sizeof z);
    for (long b = 0; b < nblocks; b++) bwrite(b, z);
    long nino_b = (ninodes + 26) / 27, nbmap = (nblocks + BT - 1) / BT;
    long super = old ? 1 + BB_OLDRESERVE : 1 + 2 * BB_SLOTSIZE;
    long boot[BW];
    if (old) {                         /* the first format: one kernel area */
        memset(boot, 0, sizeof boot);
        boot[0] = BB_MAGIC;
        boot[BB_START] = 1;
        boot[BB_BLOCKS] = BB_OLDRESERVE;
        boot[BB_SUPER] = super;
    } else bb_new(boot, BB_SLOTSIZE, super);
    bwrite(0, boot);
    memset(sb, 0, sizeof sb);
    sb[0] = FS_MAGIC;
    sb[1] = nblocks;
    sb[2] = nino_b * 27;
    sb[3] = super + 1;
    sb[4] = nino_b;
    sb[5] = sb[3] + nino_b;
    sb[6] = nbmap;
    sb[7] = sb[5] + nbmap;
    sb[8] = 1;                         /* clean */
    if (sb[7] >= nblocks) die("disk too small", 0);
    long w[BW];
    memset(w, 0, sizeof w);
    memcpy(w, sb, sizeof sb);
    bwrite(super, w);
    long t[BT];
    for (long bb = 0; bb < nbmap; bb++) {
        for (long i = 0; i < BT; i++) t[i] = (bb * BT + i < sb[7]) ? 1 : 0;
        twrite(sb[5] + bb, t);
    }
    long root[27];
    memset(root, 0, sizeof root);
    root[0] = T_DIR;
    root[1] = 2;
    root[I_MODE] = 0755;
    iwrite(1, root);
    dirlink(1, ".", 1);
    dirlink(1, "..", 1);
    if (old) {
        put_kernel(kpath, 0);
        return;
    }
    long hdr[8];                       /* the first kernel: slot A, good */
    long *k = read_kernel(kpath, hdr);
    slot_write(boot, 0, k, hdr, SLOT_GOOD);
    bb_activate(boot, 0);
    bwrite(0, boot);
    free(k);
}

/* <tbytes.h>'s byte view of tryte t (os/lib/tbytes.c's tb_encode) */
static int tb_enc(long t, unsigned char *b)
{
    long c = t < 0 ? 0x10000 - t : t;
    if (c < 0x80) { b[0] = (unsigned char)c; return 1; }
    if (c < 0x800) { b[0] = (unsigned char)(0xC0 + c / 64); b[1] = (unsigned char)(0x80 + c % 64); return 2; }
    if (c < 0x10000) {
        b[0] = (unsigned char)(0xE0 + c / 4096);
        b[1] = (unsigned char)(0x80 + c / 64 % 64);
        b[2] = (unsigned char)(0x80 + c % 64);
        return 3;
    }
    b[0] = (unsigned char)(0xF0 + c / 262144);
    b[1] = (unsigned char)(0x80 + c / 4096 % 64);
    b[2] = (unsigned char)(0x80 + c / 64 % 64);
    b[3] = (unsigned char)(0x80 + c % 64);
    return 4;
}

/* the tryte at b (n bytes left) from the byte view: its length; a byte
 * that starts no valid sequence is a tryte of its own value
 * (os/lib/tbytes.c's decode, at the end of the data) */
static int tb_dec(const unsigned char *b, long n, long *t)
{
    int c = b[0], len, i;
    long v;
    *t = c;
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c < 0xE0) { len = 2; v = c - 0xC0; }
    else if (c >= 0xE0 && c < 0xF0) { len = 3; v = c - 0xE0; }
    else if (c == 0xF0) { len = 4; v = 0; }
    else return 1;
    for (i = 1; i < len; i++) {
        if (i >= n || b[i] < 0x80 || b[i] > 0xBF) return 1;
        v = v * 64 + b[i] - 0x80;
    }
    if (len == 3 && (v < 0x800 || v > 9841)) return 1;
    if (len == 4) {
        if (v <= 0x10000 || v > 0x10000 + 9841) return 1;
        v = 0x10000 - v;
    }
    *t = v;
    return len;
}

#include "tfsexport.h"

/* tfs tbytes HOST: the file as `tfs put` would store it, in the byte
 * view, on stdout (pkg/mkmirror.py: a package carries its files so) */
static long *host_trytes(const char *host, int raw, long *count, long *magicp);

static void cmd_tbytes(const char *host)
{
    long n, magic;
    long *d = host_trytes(host, 0, &n, &magic);
    unsigned char b[4];
    for (long i = 0; i < n; i++) fwrite(b, 1, (size_t)tb_enc(d[i], b), stdout);
    if (fflush(stdout)) die("cannot write", "stdout");
    free(d);
}

/* the trytes of a host file: raw 1, a byte each (putb); raw 2, decoded
 * from the byte view (puttb); else TRX/TOB3/TLIB/TLM words as three
 * trytes each, other files as UTF-8 text */
static long *host_trytes(const char *host, int raw, long *count, long *magicp)
{
    FILE *f = fopen(host, "rb");
    if (!f) die("cannot open", host);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(size + 1);
    if (fread(buf, 1, size, f) != (size_t)size) die("read", host);
    fclose(f);
    long *data, n = 0;
    long magic = 0;
    if (size >= 8) {
        FILE *g = fopen(host, "rb");
        get_word(g, &magic);
        fclose(g);
    }
    int words = !raw && (magic == BOOT_MAGIC || magic == OBJ_MAGIC || magic == LIB_MAGIC ||
                         magic == TLM_MAGIC) && size % 8 == 0;
    data = malloc(((words ? size / 8 * 3 : size) + 3) * sizeof(long));
    if (!data) die("out of memory for", host);
    if (raw == 1) {                    /* putb: one byte per tryte, 0..255 */
        for (long i = 0; i < size; i++) data[n++] = buf[i];
    } else if (raw == 2) {             /* puttb: the byte view */
        for (long i = 0; i < size;) i += tb_dec(buf + i, size - i, &data[n++]);
    } else if (words) {                       /* TRX, TOB3, TLIB: words -> trytes */
        FILE *g = fopen(host, "rb");
        long v;
        while (get_word(g, &v)) {
            long t0 = bal(v, P9V), r = (v - t0) / P9V, t1 = bal(r, P9V);
            data[n++] = t0;
            data[n++] = t1;
            data[n++] = bal((r - t1) / P9V, P9V);
        }
        fclose(g);
    } else {
        for (long i = 0; i < size;) {
            long c = buf[i++];
            int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
            if (more) c &= (0x3F >> more);
            while (more-- > 0 && i < size) c = (c << 6) | (buf[i++] & 0x3F);
            if (c > 9841) c = '?';
            data[n++] = c;
        }
    }
    free(buf);
    *count = n;
    *magicp = magic;
    return data;
}

static void cmd_put(const char *host, const char *path, int raw)
{
    long n, magic;
    long *data = host_trytes(host, raw, &n, &magic);
    char last[256];
    long dir = nameiparent(path, last);
    long inum = dirlookup(dir, last);
    if (inum) {
        long ino[27];
        iread(inum, ino);
        if (ino[0] != T_FILE) die("exists and is not a file", path);
        ino[I_MTIME] = tfs_now();
        itrunc(inum, ino);
    } else {
        inum = ialloc(T_FILE);
        long ino[27];
        iread(inum, ino);
        ino[1] = 1;
        ino[I_MTIME] = tfs_now();
        iwrite(inum, ino);
        dirlink(dir, last, inum);
    }
    writei(inum, 0, data, n);
    {
        long ino[27];
        iread(inum, ino);
        if (magic == BOOT_MAGIC) ino[I_MODE] = 0755;
        else if (!ino[I_MODE]) ino[I_MODE] = 0644;
        iwrite(inum, ino);
    }
    free(data);
}

static void pututf8(long c)
{
    if (c < 0) return;
    if (c < 0x80) putchar((int)c);
    else if (c < 0x800) { putchar(0xC0 | (int)(c >> 6)); putchar(0x80 | (int)(c & 0x3F)); }
    else { putchar(0xE0 | (int)(c >> 12)); putchar(0x80 | (int)((c >> 6) & 0x3F)); putchar(0x80 | (int)(c & 0x3F)); }
}

int main(int argc, char **argv)
{
    if (argc < 3) die("usage: tfs mkfs|kernel|boot|upgrade|export|mkdir|mknod|put|putb|puttb|getb|cat|ls|fsck IMG ... | tbytes HOST", 0);
    char *cmd = argv[1], *path = argv[2];
    if (!strcmp(cmd, "tbytes") && argc == 3) { cmd_tbytes(path); return 0; }   /* no image: HOST */
    if (!strcmp(cmd, "mkfs8") || (strcmp(cmd, "mkfs") && tfs8_is(path))) return tfs8_main(argc, argv);
    if (!strcmp(cmd, "mkfs")) {
        if (argc != 6 && !(argc == 7 && !strcmp(argv[6], "old")))
            die("usage: tfs mkfs IMG NBLOCKS NINODES KERNEL.trx [old]", 0);
        cmd_mkfs(path, atol(argv[3]), atol(argv[4]), argv[5], argc == 7);
        bmap_flush();
        fclose(img);
        return 0;
    }
    img = fopen(path, "r+b");
    if (!img) die("cannot open", path);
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
    else if (!strcmp(cmd, "upgrade") && argc == 3) cmd_upgrade();
    else if (!strcmp(cmd, "export") && argc == 5) cmd_export(argv[3], argv[4]);
    else if (!strcmp(cmd, "mkdir") && argc == 4) {
        char last[256];
        long dir = nameiparent(argv[3], last);
        if (!dirlookup(dir, last)) make_dir(dir, last);
    } else if (!strcmp(cmd, "mknod") && argc == 6) {
        char last[256];
        long dir = nameiparent(argv[3], last), ino[27];
        long inum = dirlookup(dir, last);
        if (!inum) {
            inum = ialloc(T_DEV);
            iread(inum, ino);
            ino[1] = 1;
            ino[I_RDEV] = atol(argv[4]) * 81 + atol(argv[5]);
            iwrite(inum, ino);
            dirlink(dir, last, inum);
        } else {                                       /* a device stays, with these numbers */
            iread(inum, ino);
            if (ino[0] == T_DEV) {
                ino[I_RDEV] = atol(argv[4]) * 81 + atol(argv[5]);
                iwrite(inum, ino);
            }
        }
    } else if (!strcmp(cmd, "put") && argc == 5) cmd_put(argv[3], argv[4], 0);
    else if (!strcmp(cmd, "putb") && argc == 5) cmd_put(argv[3], argv[4], 1);
    else if (!strcmp(cmd, "puttb") && argc == 5) cmd_put(argv[3], argv[4], 2);
    else if (!strcmp(cmd, "getb") && argc == 5) {         /* trytes 0..255 -> bytes */
        long inum = namei(argv[3]), ino[27];
        if (!inum) die("not found", argv[3]);
        iread(inum, ino);
        long *d = malloc((ino[2] + 1) * sizeof(long));
        readi(inum, 0, d, ino[2]);
        FILE *o = fopen(argv[4], "wb");
        if (!o) die("cannot write", argv[4]);
        for (long i = 0; i < ino[2]; i++) {
            if (d[i] < 0 || d[i] > 255) die("not a byte file (a tryte outside 0..255)", argv[3]);
            fputc((int)d[i], o);
        }
        fclose(o);
        free(d);
    }
    else if (!strcmp(cmd, "grow") && (argc == 4 || argc == 5)) cmd_grow(atol(argv[3]), argc == 5 ? atol(argv[4]) : 0);
    else if (!strcmp(cmd, "chmod") && argc == 5) {
        long inum = namei(argv[4]), ino[27];
        if (!inum) die("not found", argv[4]);
        iread(inum, ino);
        ino[I_MODE] = strtol(argv[3], 0, 8);
        iwrite(inum, ino);
    } else if (!strcmp(cmd, "chown") && argc == 6) {
        long inum = namei(argv[5]), ino[27];
        if (!inum) die("not found", argv[5]);
        iread(inum, ino);
        ino[I_UID] = atol(argv[3]);
        ino[I_GID] = atol(argv[4]);
        iwrite(inum, ino);
    }
    else if (!strcmp(cmd, "cat") && argc == 4) {
        long inum = namei(argv[3]), ino[27];
        if (!inum) die("not found", argv[3]);
        iread(inum, ino);
        long *d = malloc((ino[2] + 1) * sizeof(long));
        readi(inum, 0, d, ino[2]);
        for (long i = 0; i < ino[2]; i++) pututf8(d[i]);
        free(d);
    } else if (!strcmp(cmd, "ls") && argc == 4) {
        long inum = namei(argv[3]), ino[27], e[DIRENT];
        if (!inum) die("not found", argv[3]);
        iread(inum, ino);
        for (long off = 0; off < ino[2]; off += DIRENT) {
            readi(inum, off, e, DIRENT);
            long n = e[0] + e[1] * P9V + e[2] * P9V * P9V, ci[27];
            if (!n) continue;
            iread(n, ci);
            printf("%5ld %d %7ld  ", n, (int)ci[0], ci[2]);
            for (int k = 0; k < NAMELEN && e[3 + k]; k++) pututf8(e[3 + k]);
            putchar('\n');
        }
    } else if (!strcmp(cmd, "fsck") && (argc == 3 || (argc == 4 && (!strcmp(argv[3], "-y") || !strcmp(argv[3], "-p"))))) {
        int r = cmd_fsck(argc == 4);
        bmap_flush();
        fclose(img);
        return r;
    } else die("bad command or arguments", cmd);
    bmap_flush();
    fclose(img);
    return 0;
}
