/* newfs - make an empty TFS on a block device, inside trinix (newfs(8))
 *
 *   newfs [-i INODES] [-n] DEVICE         e.g. newfs /dev/nvme0n1p3
 *
 * The binary TFS of byte machines (tools/tfs8.c's layout, through
 * tools/tfscore.h): the whole device, a boot block with two empty kernel
 * slots, the superblock, the inodes (one for every 16 blocks unless -i),
 * the bitmap and a root directory, marked clean. Only these blocks are
 * written: the kernel zeroes a data block when a file takes it. -n prints
 * the layout and writes nothing. A mounted device is refused (EBUSY).
 * Exit status 0, or 1 with a message.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include "wio.h"

static int dfd;

#ifdef __trivm__
int main(void)
{
    fprintf(stderr, "newfs: trivm has no block devices to make a file system on\n");
    return 1;
}
#else
#define TFS8 1                         /* the binary TFS */

static void raw_read8(long b, unsigned char *d)
{
    if (lseek(dfd, b * 4096, SEEK_SET) < 0 || read(dfd, d, 4096) != 4096) {
        fprintf(stderr, "newfs: cannot read block %ld\n", b);
        exit(1);
    }
}

static void raw_write8(long b, unsigned char *d)
{
    if (lseek(dfd, b * 4096, SEEK_SET) < 0 || write(dfd, d, 4096) != 4096) {
        perror("newfs: write");
        fprintf(stderr, "newfs: cannot write block %ld\n", b);
        exit(1);
    }
}

#include "tfscore.h"
/* tfsboot.h's kernel loading is tfs's; newfs writes empty slots only */
static long *read_kernel(const char *path, long *hdr) { (void)path; (void)hdr; return 0; }
static void cmd_put(const char *host, const char *path, int raw) { (void)host; (void)path; (void)raw; }
#include "tfsboot.h"

#define SLOT8 128                      /* tfs8.c's kernel slot size */

int main(int argc, char **argv)
{
    long ninodes = 0;
    int dry = 0;
    char *dev = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n")) dry = 1;
        else if (!strcmp(argv[i], "-i") && i + 1 < argc) ninodes = atol(argv[++i]);
        else if (argv[i][0] == '-' || dev) { fprintf(stderr, "usage: newfs [-i INODES] [-n] DEVICE\n"); return 1; }
        else dev = argv[i];
    }
    if (!dev) { fprintf(stderr, "usage: newfs [-i INODES] [-n] DEVICE\n"); return 1; }
    dfd = open(dev, dry ? O_RDONLY : O_RDWR);
    if (dfd < 0) { perror(dev); return 1; }
    long bytes = lseek(dfd, 0, SEEK_END);
    if (bytes < 0) { perror(dev); return 1; }
    long nblocks = bytes / 4096;
    if (!ninodes) ninodes = nblocks / 16;
    if (ninodes < 64) ninodes = 64;
    long nib = (ninodes + IPB - 1) / IPB, nbmap = (nblocks + BT - 1) / BT, super = 1 + 2 * SLOT8;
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
    if (sb[7] + 16 >= nblocks) { fprintf(stderr, "newfs: %s: too small (%ld blocks)\n", dev, nblocks); return 1; }
    printf("%s: %ld blocks of 4096 bytes (%ld MB), %ld inodes, data from block %ld\n",
           dev, nblocks, nblocks / 256, sb[2], sb[7]);
    if (dry) return 0;
    long w[BW], t[BT], boot[BW];
    memset(w, 0, sizeof w);
    for (long b = 0; b < sb[7]; b++) {             /* the boot block, slots, superblock, inodes, bitmap */
        bwrite(b, w);
        if (b % 4096 == 4095) { printf("\r%ld/%ld", b + 1, sb[7]); fflush(stdout); }
    }
    bwrite(sb[7], w);                             /* the root directory's first block, taken next */
    bb_new(boot, SLOT8, super);
    bwrite(0, boot);
    sbno = super;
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
    bmap_flush();
    if (fsync(dfd) < 0) { perror("newfs: fsync"); return 1; }
    close(dfd);
    printf("\r%s: made; mount it with mount %s DIR\n", dev, dev);
    return 0;
}
#endif
