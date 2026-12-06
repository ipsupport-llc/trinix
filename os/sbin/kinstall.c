/* kinstall [-t A|B] KERNEL [MAP] - install a kernel into a kernel slot of the
 * disk, through /dev/disk (the boot block: <sys/boot.h>), on every
 * machine (docs/ARCH-PORT.md "The rule for every port"). The kernel is
 * the machine's own format: a raw-linked TRX on trivm (its words go to
 * the slot), an ELF file elsewhere (the file in words; the firmware
 * loads its segments).
 *
 * The kernel goes into the slot that is not running now (kernel.bootslot),
 * with its checksum, and only then (fsync: on the host's disk first) does
 * one write of the boot block, fsynced too, make that slot the active
 * one, on trial: the BIOS boots it next, and falls
 * back to the other slot if it fails its checksum or never reaches a good
 * start (init confirms one) within the boot block's tries. MAP, the
 * kernel's symbols, is copied to /boot/kernel.<slot>.map for insmod.
 * The new slot uses the running base tree, or with -t the tree named
 * (sysupdate, which has written the idle tree: the one write of the
 * boot block switches kernel and base together).
 *
 * kinstall -l - the boot block as it is on the disk now (/proc/bootinfo
 * is what the firmware found at boot): the slot that runs, the active
 * one, and each slot's state, tree and build id.
 *
 * kinstall -r - the running slot active again, the other one (a trial
 * that did not start) bad: what a board's bootfat service does when
 * U-Boot fell back to the previous kernel (bootfat(8)), as the BIOS
 * does itself elsewhere. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/boot.h>

#ifdef __trivm__
#define BLOCK 2187                       /* trytes in a disk block */
#else
#define BLOCK 4096                       /* bytes in a disk block */
#endif
#define BW (BLOCK / (long)sizeof(long))  /* words in it */

static long bb[BW], w[BW];
static long *slot(long s) { return bb + BB_SLOT + s * BB_SLOTW; }

/* the slot the running kernel came from: 0, 1, or -1 */
static long booted(void)
{
    char b[8];
    int fd = open("/proc/sys/kernel/bootslot", O_RDONLY);
    long n = fd < 0 ? 0 : read(fd, b, sizeof b);
    if (fd >= 0) close(fd);
    return n > 0 && b[0] == 'A' ? 0 : n > 0 && b[0] == 'B' ? 1 : -1;
}

/* the build id after "C compiler) " in the kernel's version string,
 * found while the image streams by */
static const char key[] = "C compiler) #";
static long km, kbuild, spaces;

static void scan(char *t, long n, long *out)
{
    for (long i = 0; i < n; i++) {
        long c = t[i];
        if (kbuild > 0) {
            if (kbuild >= SL_BUILDN - 1 || c <= 0 || c == '\n' || (c == ' ' && ++spaces == 2)) kbuild = -1;
            else out[kbuild++] = c;
            continue;
        }
        if (kbuild < 0) continue;
        if (c != key[km]) { km = c == key[0]; continue; }
        if (key[++km] == 0) { out[0] = '#'; kbuild = 1; }
    }
}

static int copy(char *from, char *to)
{
    static char buf[BLOCK];
    int in = open(from, O_RDONLY), out = in < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    long n;
    if (in < 0 || out < 0) return -1;
    while ((n = read(in, buf, BLOCK)) > 0) if (write(out, buf, n) != n) return -1;
    close(in);
    close(out);
    return 0;
}

/* open the kernel: its size in words, entry and load address; the file
 * is then at the first word of what goes into the slot, or -1 */
static int kernel_open(char *path, long *words, long *entry, long *load)
{
    int in = open(path, O_RDONLY);
    if (in < 0) { perror(path); return -1; }
#ifdef __trivm__
    long h[8];
    if (read(in, (char *)h, 8 * sizeof(long)) != 8 * (long)sizeof(long) || h[0] != BB_MAGIC || h[7] != 1) {
        fprintf(stderr, "kinstall: %s is not a raw-linked kernel image (tld -r)\n", path);
        return -1;
    }
    *words = h[3];
    *entry = h[1];
    *load = h[2];
#else
    unsigned char e[64], p[56];
    if (read(in, (char *)e, 64) != 64 || e[0] != 127 || e[1] != 'E' || e[2] != 'L' || e[3] != 'F' || e[4] != 2) {
        fprintf(stderr, "kinstall: %s is not an ELF64 kernel\n", path);
        return -1;
    }
    long size = lseek(in, 0, SEEK_END), phoff = 0, lo = -1;
    long phsz = e[54] + 256 * e[55], phn = e[56] + 256 * e[57];
    *entry = 0;
    for (int j = 7; j >= 0; j--) { *entry = *entry * 256 + e[24 + j]; phoff = phoff * 256 + e[32 + j]; }
    for (long i = 0; i < phn; i++) {
        long pa = 0;
        lseek(in, phoff + i * phsz, SEEK_SET);
        if (read(in, (char *)p, 56) != 56) break;
        if (p[0] != 1 || p[1] || p[2] || p[3]) continue;          /* PT_LOAD */
        for (int j = 7; j >= 0; j--) pa = pa * 256 + p[24 + j];
        if (lo < 0 || pa < lo) lo = pa;
    }
    *words = (size + (long)sizeof(long) - 1) / (long)sizeof(long);
    *load = lo < 0 ? 0 : lo;
    lseek(in, 0, SEEK_SET);
#endif
    return in;
}

/* the boot block into bb: the disk, open for writing too when rw, or -1 */
static int boot_block(int rw)
{
    int disk = open("/dev/disk", rw ? O_RDWR : O_RDONLY);
    if (disk < 0) { perror("/dev/disk"); return -1; }
    if (read(disk, (char *)bb, BLOCK) != BLOCK || bb[0] != BB_MAGIC) {
        fprintf(stderr, "kinstall: no boot block on /dev/disk\n");
        return -1;
    }
    if (bb[BB_VER] != BB_VERSION) {
        fprintf(stderr, "kinstall: the disk has the old boot block (one kernel);\n"
                        "          run tfs upgrade on the image (on the host) first\n");
        return -1;
    }
    return disk;
}

/* kinstall -l: the slots as the boot block has them now */
static int list(void)
{
    static const char *st[] = { "empty", "good", "trial", "bad" };
    long b = booted();
    if (boot_block(0) < 0) return 1;
    printf("running %c, active %c, tries %ld of %ld\n", b < 0 ? '-' : (int)('A' + b), (int)('A' + bb[BB_ACTIVE]),
           bb[BB_TRIES], bb[BB_MAXTRIES]);
    for (long s = 0; s < 2; s++) {
        long *sl = slot(s), k = sl[SL_STATE];
        printf("slot %c: %s, tree %c", (int)('A' + s), k >= 0 && k < 4 ? st[k] : "?", (int)('A' + (bb[BB_TREE + s] == 1)));
        if (sl[SL_WORDS] > 0 && sl[SL_BUILD]) {
            printf(", ");
            for (int i = 0; i < SL_BUILDN && sl[SL_BUILD + i]; i++) putchar((int)sl[SL_BUILD + i]);
        }
        putchar('\n');
    }
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: kinstall [-t A|B] kernel [kernel.map]\n       kinstall -l\n       kinstall -r\n");
    return 2;
}

/* kinstall -r: back to the running slot */
static int revert(void)
{
    long b = booted();
    if (b < 0) { fprintf(stderr, "kinstall: the running slot is not known (kernel.bootslot)\n"); return 1; }
    int disk = boot_block(1);
    if (disk < 0) return 1;
    if (bb[BB_ACTIVE] == b) return 0;
    long *sl = slot(b), *other = slot(1 - b);
    if (other[SL_STATE] == SLOT_TRIAL) other[SL_STATE] = SLOT_BAD;
    if (sl[SL_STATE] != SLOT_GOOD) sl[SL_STATE] = SLOT_GOOD;   /* it runs, so it starts */
    bb[BB_ACTIVE] = b;                       /* words 1..5 mirror the active slot */
    bb[BB_START] = sl[SL_START];
    bb[BB_BLOCKS] = sl[SL_BLOCKS];
    bb[BB_WORDS] = sl[SL_WORDS];
    bb[BB_LOAD] = sl[SL_LOAD];
    bb[BB_ENTRY] = sl[SL_ENTRY];
    bb[BB_TRIES] = 0;
    lseek(disk, 0, SEEK_SET);
    if (write(disk, (char *)bb, BLOCK) != BLOCK || fsync(disk) < 0) { perror("/dev/disk"); return 1; }
    printf("kinstall: slot %c is active again\n", (int)('A' + b));
    return 0;
}

int main(int argc, char **argv)
{
    long words, entry, load, tree = -1;
    if (argc == 2 && !strcmp(argv[1], "-l")) return list();
    if (argc == 2 && !strcmp(argv[1], "-r")) return revert();
    if (argc > 1 && !strcmp(argv[1], "-t")) {
        if (argc < 3 || (strcmp(argv[2], "A") && strcmp(argv[2], "B"))) return usage();
        tree = argv[2][0] == 'B';
        argc -= 2;
        argv += 2;
    }
    if (argc != 2 && argc != 3) return usage();
    int in = kernel_open(argv[1], &words, &entry, &load);
    if (in < 0) return 1;
    int disk = boot_block(1);
    if (disk < 0) return 1;
    long b = booted(), act = bb[BB_ACTIVE];
    long t = b >= 0 ? 1 - b : slot(act)[SL_STATE] == SLOT_TRIAL ? act : 1 - act;
    long *sl = slot(t), ab[2], build[SL_BUILDN];
    if ((words + BW - 1) / BW > sl[SL_BLOCKS]) { fprintf(stderr, "kinstall: kernel too big for a kernel slot\n"); return 1; }
    ab[0] = ab[1] = 0;
    memset(build, 0, sizeof build);
    lseek(disk, sl[SL_START] * BLOCK, SEEK_SET);
    for (long left = words; left > 0; left -= BW) {
        long k = left < BW ? left : BW, n;
        memset(w, 0, sizeof w);
        n = read(in, (char *)w, k * (long)sizeof(long));        /* the ELF's last word may be short */
        if (n <= (k - 1) * (long)sizeof(long)) { fprintf(stderr, "kinstall: short kernel image\n"); return 1; }
        boot_sum_step(ab, w, k);
        scan((char *)w, n, build);
        if (write(disk, (char *)w, BLOCK) != BLOCK) { perror("/dev/disk"); return 1; }
    }
    bb[BB_GEN] = bb[BB_GEN] + 1;
    sl[SL_WORDS] = words;
    sl[SL_LOAD] = load;
    sl[SL_ENTRY] = entry;
    sl[SL_SUM] = boot_sum_end(ab);
    sl[SL_STATE] = SLOT_TRIAL;
    sl[SL_GEN] = bb[BB_GEN];
    bb[BB_TREE + t] = tree >= 0 ? tree : bb[BB_TREE + (b >= 0 ? b : act)];  /* -t: the tree an update wrote;
                                                                          * else the running one */
    sl[SL_TIME] = time(0);
    for (int i = 0; i < SL_BUILDN; i++) sl[SL_BUILD + i] = kbuild ? build[i] : 0;
    bb[BB_ACTIVE] = t;                       /* words 1..5 mirror the active slot */
    bb[BB_START] = sl[SL_START];
    bb[BB_BLOCKS] = sl[SL_BLOCKS];
    bb[BB_WORDS] = words;
    bb[BB_LOAD] = load;
    bb[BB_ENTRY] = entry;
    bb[BB_TRIES] = 0;
    if (fsync(disk) < 0) { perror("/dev/disk"); return 1; }   /* the kernel on the host's disk before the switch */
    lseek(disk, 0, SEEK_SET);                /* the one write that switches */
    if (write(disk, (char *)bb, BLOCK) != BLOCK || fsync(disk) < 0) { perror("/dev/disk"); return 1; }
    char map[32];                            /* this slot's symbols, for insmod */
    snprintf(map, sizeof map, "/boot/kernel.%c.map", (int)('A' + t));
    if (argc == 3) { if (copy(argv[2], map) < 0) perror(map); }
    else unlink(map);                        /* not the old kernel's */
    printf("kinstall: %ld words in slot %c, entry %ld, tree %c; reboot to use it (on trial: slot %c stays the fallback)\n",
           words, (int)('A' + t), entry, (int)('A' + (bb[BB_TREE + t] == 1)), (int)('A' + 1 - t));
    return 0;
}
