/* kinstall KERNEL [MAP] - install a kernel into a kernel slot of the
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
 * kernel's symbols, is copied to /boot/kernel.<slot>.map for insmod. */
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

int main(int argc, char **argv)
{
    long words, entry, load;
    if (argc != 2 && argc != 3) { fprintf(stderr, "usage: kinstall kernel [kernel.map]\n"); return 2; }
    int in = kernel_open(argv[1], &words, &entry, &load);
    if (in < 0) return 1;
    int disk = open("/dev/disk", O_RDWR);
    if (disk < 0) { perror("/dev/disk"); return 1; }
    if (read(disk, (char *)bb, BLOCK) != BLOCK || bb[0] != BB_MAGIC) {
        fprintf(stderr, "kinstall: no boot block on /dev/disk\n");
        return 1;
    }
    if (bb[BB_VER] != BB_VERSION) {
        fprintf(stderr, "kinstall: the disk has the old boot block (one kernel);\n"
                        "          run tfs upgrade on the image (on the host) first\n");
        return 1;
    }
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
    bb[BB_TREE + t] = bb[BB_TREE + (b >= 0 ? b : act)];      /* a new kernel, the same base tree */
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
    printf("kinstall: %ld words in slot %c, entry %ld; reboot to use it (on trial: slot %c stays the fallback)\n",
           words, (int)('A' + t), entry, (int)('A' + 1 - t));
    return 0;
}
