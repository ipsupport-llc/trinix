/* fsck - check a TFS file system inside trinix (the checker is
 * tools/tfsck.h over tools/tfscore.h, the same code tfs runs on the
 * host). On trivm the disk is trivm's TFS, a block 2187 trytes; on a
 * binary machine (riscv64) the binary TFS, a block 4096 bytes.
 *
 *   fsck [-n|-y|-p] [-f] [device]     default device /dev/disk
 *
 *   -n  only report (the default)      -y, -p  repair
 *   -f  check even when the file system is marked clean
 *
 * Repairs need the root mounted read-only (init runs fsck -p at boot
 * before the root is made writable). Exit status: 0 clean, 1 errors
 * repaired, 4 errors left, 8 usage or I/O error.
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
static void raw_read(long b, long *w)
{
    char t[2187];
    if (lseek(dfd, b * 2187, SEEK_SET) < 0 || read(dfd, t, 2187) != 2187) {
        fprintf(stderr, "fsck: cannot read block %ld\n", b);
        exit(8);
    }
    for (int i = 0; i < 729; i++) w[i] = t[3 * i] + t[3 * i + 1] * P9V + t[3 * i + 2] * P9V * P9V;
}

static void raw_write(long b, long *w)
{
    char t[2187];
    for (int i = 0; i < 729; i++) {
        long v = w[i], t0 = bal(v, P9V), r = (v - t0) / P9V, t1 = bal(r, P9V);
        t[3 * i] = (char)t0;
        t[3 * i + 1] = (char)t1;
        t[3 * i + 2] = (char)bal((r - t1) / P9V, P9V);
    }
    if (lseek(dfd, b * 2187, SEEK_SET) < 0 || write(dfd, t, 2187) != 2187) {
        fprintf(stderr, "fsck: cannot write block %ld\n", b);
        exit(8);
    }
}
#else
#define TFS8 1                         /* the binary TFS */

static void raw_read8(long b, unsigned char *d)
{
    if (lseek(dfd, b * 4096, SEEK_SET) < 0 || read(dfd, d, 4096) != 4096) {
        fprintf(stderr, "fsck: cannot read block %ld\n", b);
        exit(8);
    }
}

static void raw_write8(long b, unsigned char *d)
{
    if (lseek(dfd, b * 4096, SEEK_SET) < 0 || write(dfd, d, 4096) != 4096) {
        fprintf(stderr, "fsck: cannot write block %ld\n", b);
        exit(8);
    }
}
#endif

#include "tfscore.h"
static void ck_sync(void)
{
    if (fsync(dfd) < 0) { perror("fsck: sync"); exit(8); }
}

#include "tfsck.h"

static int root_readonly(void)
{
    char v[8];
    int fd = open("/proc/sys/fs/readonly", O_RDONLY);
    long n = fd >= 0 ? read(fd, v, sizeof v) : 0;
    if (fd >= 0) close(fd);
    return n > 0 && v[0] == '1';
}

int main(int argc, char **argv)
{
    int repair = 0, force = 0;
    char *dev = "/dev/disk";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "-p")) repair = 1;
        else if (!strcmp(argv[i], "-n")) repair = 0;
        else if (!strcmp(argv[i], "-f")) force = 1;
        else if (argv[i][0] == '-') { fprintf(stderr, "usage: fsck [-n|-y|-p] [-f] [device]\n"); return 8; }
        else dev = argv[i];
    }
    if (repair && !strcmp(dev, "/dev/disk") && !root_readonly()) {
        fprintf(stderr, "fsck: / is mounted read-write; repairs need it read-only\n"
                        "      (mount -o remount,ro /, or boot single-user)\n");
        return 8;
    }
    dfd = open(dev, repair ? O_RDWR : O_RDONLY);
    if (dfd < 0) { perror(dev); return 8; }
    load_sb();
    if (!force && sb[SB_STATE] == 1) {
        printf("%s: clean (fsck -f checks anyway)\n", dev);
        return 0;
    }
    int r = cmd_fsck(repair);
    bmap_flush();
    close(dfd);
    return r;
}
