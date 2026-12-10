/* newfs_msdos - make an empty FAT32 file system on a device
 * (newfs_msdos(8))
 *
 *   newfs_msdos [-L LABEL] [-n] DEVICE
 *
 * DEVICE is a whole device or a partition (/dev/nvme0n1p1, /dev/sda1)
 * or an image file; the file system covers it whole: a boot sector
 * with the BPB Microsoft's FAT32 specification gives (512-byte
 * sectors, a cluster size chosen from the size as its table does, 32
 * reserved sectors, two FATs), the FSInfo sector and its backup, the
 * backup boot sector at 6, the FATs with their media and end-of-chain
 * entries, and an empty root directory cluster with the volume label.
 * A device below FAT32's smallest count (65525 clusters, about 32 MB)
 * is refused. -n prints the layout and writes nothing. A mounted
 * device is refused by the kernel (EBUSY).
 *
 * U-Boot's fatload and trinix's bootfat(8) read and write the result.
 * Exit status 0, or 1 with a message, 2 for a wrong command line.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SEC 512
#define RSVD 32L                         /* reserved sectors */
#define NFATS 2
#define MINCLUSTERS 65525L               /* FAT32's smallest cluster count */

static int fd;
static const char *dev;

static void die(const char *msg)
{
    fprintf(stderr, "newfs_msdos: %s: %s\n", dev, msg);
    exit(1);
}

static void put16(unsigned char *p, long v) { p[0] = v & 255; p[1] = v >> 8 & 255; }
static void put32(unsigned char *p, long v) { put16(p, v & 65535); put16(p + 2, v >> 16 & 65535); }

static void wr(long sector, const unsigned char *buf)
{
    if (lseek(fd, sector * SEC, SEEK_SET) < 0 || write(fd, buf, SEC) != SEC)
        die("write failed");
}

/* the cluster size Microsoft's table gives for the size, in sectors */
static long pick_spc(long totsec)
{
    if (totsec <= 532480) return 1;      /* up to 260 MB: 0.5 KiB */
    if (totsec <= 16777216) return 8;    /* up to 8 GiB: 4 KiB */
    if (totsec <= 33554432) return 16;   /* up to 16 GiB: 8 KiB */
    if (totsec <= 67108864) return 32;   /* up to 32 GiB: 16 KiB */
    return 64;                           /* over that: 32 KiB */
}

/* sectors a FAT takes: the specification's estimate, then the fixed
 * point (a bigger FAT leaves fewer clusters, never needing a bigger
 * FAT again) */
static long fat_sectors(long totsec, long spc)
{
    long t1 = totsec - RSVD, t2 = 128 * spc + NFATS;   /* a FAT sector covers 128 clusters */
    long fatsz = (t1 + t2 - 1) / t2;
    for (;;) {
        long n = (totsec - RSVD - NFATS * fatsz) / spc;
        long need = (n + 2 + 127) / 128;             /* +2: clusters are counted from 2 */
        if (need <= fatsz) return fatsz;             /* a sector too many is fine */
        fatsz = need;
    }
}

/* a volume label as the 11 bytes of a directory entry, or 0 on a bad one */
static int mklabel(const char *name, unsigned char out[11])
{
    memset(out, ' ', 11);
    long n = (long)strlen(name);
    if (n < 1 || n > 11) return 0;
    for (long i = 0; i < n; i++) {
        char c = name[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == ' ' && i && i < n - 1) { out[i] = c; continue; }
        if (c <= ' ' || c >= 127 || strchr("\"*+,./:;<=>?[\\]|", c)) return 0;
        out[i] = c;
    }
    return 1;
}

int main(int argc, char **argv)
{
    unsigned char label[11], sec[SEC];
    int dry = 0;
    const char *lname = "NO NAME";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n")) dry = 1;
        else if (!strcmp(argv[i], "-L") && i + 1 < argc) lname = argv[++i];
        else if (argv[i][0] == '-' || dev) {
            fprintf(stderr, "usage: newfs_msdos [-L LABEL] [-n] DEVICE\n");
            return 2;
        } else dev = argv[i];
    }
    if (!dev) { fprintf(stderr, "usage: newfs_msdos [-L LABEL] [-n] DEVICE\n"); return 2; }
    if (!mklabel(lname, label)) { fprintf(stderr, "newfs_msdos: %s: not a volume label\n", lname); return 1; }
    fd = open(dev, dry ? O_RDONLY : O_RDWR);
    if (fd < 0) { fprintf(stderr, "newfs_msdos: %s: %s\n", dev, strerror(errno)); return 1; }
    long bytes = lseek(fd, 0, SEEK_END);
    if (bytes <= 0) die("cannot tell the size");
    long totsec = bytes / SEC, spc = pick_spc(totsec), fatsz = fat_sectors(totsec, spc);
    long data = totsec - RSVD - NFATS * fatsz, nclusters = data / spc;
    if (nclusters < MINCLUSTERS) {
        fprintf(stderr, "newfs_msdos: %s: %ld sectors give %ld clusters; FAT32 wants at least %ld (about 32 MB)\n",
                dev, totsec, nclusters, MINCLUSTERS);
        return 1;
    }
    if (totsec > 0xFFFFFFFFL) { fprintf(stderr, "newfs_msdos: %s: past 2 TiB\n", dev); return 1; }
    printf("%s: %ld sectors of 512 bytes (%ld MB): FAT32, %ld sectors a cluster, "
           "2 FATs of %ld sectors at %ld, %ld clusters, label \"%s\"\n",
           dev, totsec, totsec / 2048, spc, fatsz, RSVD, nclusters, lname);
    if (dry) return 0;

    /* the boot sector */
    memset(sec, 0, SEC);
    sec[0] = 0xEB; sec[1] = 0x58; sec[2] = 0x90;
    memcpy(sec + 3, "TRINIX  ", 8);
    put16(sec + 11, SEC);
    sec[13] = (unsigned char)spc;
    put16(sec + 14, RSVD);
    sec[16] = NFATS;
    sec[21] = 0xF8;                      /* media: fixed */
    put16(sec + 24, 63);                 /* geometry for those who ask */
    put16(sec + 26, 255);
    put32(sec + 28, 0);                  /* hidden sectors */
    put32(sec + 32, totsec);
    put32(sec + 36, fatsz);
    put32(sec + 44, 2);                  /* the root directory's cluster */
    put16(sec + 48, 1);                  /* the FSInfo sector */
    put16(sec + 50, 6);                  /* the backup boot sector */
    sec[64] = 0x80;
    sec[66] = 0x29;
    put32(sec + 67, (long)time(0) ^ (long)getpid() * 4177);
    memcpy(sec + 71, label, 11);
    memcpy(sec + 82, "FAT32   ", 8);
    sec[510] = 0x55; sec[511] = 0xAA;
    wr(0, sec);
    wr(6, sec);                          /* its backup */

    /* the FSInfo sector, and its backup next to the backup boot sector */
    memset(sec, 0, SEC);
    put32(sec + 0, 0x41615252L);
    put32(sec + 484, 0x61417272L);
    put32(sec + 488, nclusters - 1);     /* all free but the root's */
    put32(sec + 492, 3);
    put32(sec + 508, 0xAA550000L);
    wr(1, sec);
    wr(7, sec);
    memset(sec, 0, SEC);
    put32(sec + 508, 0xAA550000L);
    for (long s = 2; s <= 5; s++) wr(s, sec);
    wr(8, sec);

    /* the FATs: zero, then the media, end-of-chain and root entries */
    memset(sec, 0, SEC);
    long written = 0;
    for (long k = 0; k < NFATS; k++)
        for (long s = 0; s < fatsz; s++) {
            wr(RSVD + k * fatsz + s, sec);
            if (++written % 2048 == 2047) { printf("\r%ld/%ld", written, (long)NFATS * fatsz); fflush(stdout); }
        }
    memset(sec, 0, SEC);
    put32(sec + 0, 0x0FFFFFF8L);         /* media */
    put32(sec + 4, 0x0FFFFFFFL);
    put32(sec + 8, 0x0FFFFFFFL);         /* the root directory's cluster */
    for (long k = 0; k < NFATS; k++) wr(RSVD + k * fatsz, sec);

    /* the root directory: the volume label, then nothing */
    memset(sec, 0, SEC);
    memcpy(sec, label, 11);
    sec[11] = 0x08;
    wr(RSVD + NFATS * fatsz, sec);
    for (long s = 1; s < spc; s++) { memset(sec, 0, SEC); wr(RSVD + NFATS * fatsz + s, sec); }
    if (fsync(fd) < 0) die("fsync failed");
    close(fd);
    if (NFATS * fatsz > 2047) printf("\r");
    printf("%s: made\n", dev);
    return 0;
}
