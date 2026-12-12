/* fdisk - show or change a disk's partition table, GPT or MBR (fdisk(8))
 *
 *   fdisk DISK                        the table
 *   fdisk [-f] DISK init [gpt|mbr]    a new empty table, GPT unless mbr (refused
 *                                     while partitions exist, unless -f)
 *   fdisk DISK add [SIZE] [TYPE]      a partition in the largest free gap, SIZE like
 *                                     512M or 20G (default: all of the gap), TYPE tfs
 *                                     (the default), fat, or for MBR a hex type byte
 *   fdisk DISK del N                  remove partition N
 *
 * DISK is a whole disk: /dev/nvme0n1, /dev/sda, /dev/mmcblk1. Partitions
 * start on 1 MiB boundaries. GPT: 128 entries of 128 bytes from sector 2,
 * the backup entries and header at the disk's end, CRC32s over both;
 * a protective MBR in sector 0. Type GUIDs: tfs 7472696E-6978-4654-9346-
 * 545249584654 (trinix's own), fat the basic data GUID U-Boot and others
 * read. After a change the kernel reads the table again (BLKRRPART), so
 * /dev/nvme0n1p3 appears at once; while a partition of the disk is
 * mounted it refuses, and the change counts from the next boot.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define SEC 512
#define ALIGN 2048UL                          /* sectors: 1 MiB */
#define NENT 128                              /* GPT entries */
#define ESZ 128
#define ESEC (NENT * ESZ / SEC)               /* 32 sectors of entries */
#define MAXP NENT

/* tfs and FAT (basic data) type GUIDs, in the on-disk byte order */
static const unsigned char GUID_TFS[16] = { 0x6e, 0x69, 0x72, 0x74, 0x78, 0x69, 0x54, 0x46,
                                            0x93, 0x46, 0x54, 0x52, 0x49, 0x58, 0x46, 0x54 };
static const unsigned char GUID_FAT[16] = { 0xa2, 0xa0, 0xd0, 0xeb, 0xe5, 0xb9, 0x33, 0x44,
                                            0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7 };

struct part { int used; unsigned long first, count; int mbrtype; unsigned char type[16], uniq[16]; unsigned char name[72]; };
static struct part p[MAXP];
static int gpt, nslots;                       /* the table's kind; 4 or NENT slots */
static unsigned long nsec;
static unsigned char disk_guid[16];
static int fd;
static const char *disk;

static unsigned long le(const unsigned char *b, int n) { unsigned long v = 0; for (int i = n - 1; i >= 0; i--) v = v << 8 | b[i]; return v; }
static void put(unsigned char *b, unsigned long v, int n) { for (int i = 0; i < n; i++) b[i] = (unsigned char)(v >> 8 * i); }

static unsigned long crc32(const unsigned char *b, long n)
{
    unsigned long c = 0xffffffffUL;
    for (long i = 0; i < n; i++) {
        c ^= b[i];
        for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xedb88320UL : c >> 1;
    }
    return c ^ 0xffffffffUL;
}

static int rd(unsigned long s, void *buf, long n)
{
    return lseek(fd, (long)(s * SEC), SEEK_SET) >= 0 && read(fd, buf, n) == n ? 0 : -1;
}

static int wr(unsigned long s, const void *buf, long n)
{
    return lseek(fd, (long)(s * SEC), SEEK_SET) >= 0 && write(fd, buf, n) == n ? 0 : -1;
}

static void random_guid(unsigned char *g)
{
    int r = open("/dev/urandom", O_RDONLY);
    if (r < 0 || read(r, g, 16) != 16) for (int i = 0; i < 16; i++) g[i] = (unsigned char)rand();
    if (r >= 0) close(r);
    g[7] = (g[7] & 0x0f) | 0x40;              /* version 4 */
    g[8] = (g[8] & 0x3f) | 0x80;
}

static void guid_str(const unsigned char *g, char *out)
{
    sprintf(out, "%08lX-%04lX-%04lX-%02X%02X-%02X%02X%02X%02X%02X%02X", le(g, 4), le(g + 4, 2), le(g + 6, 2),
            g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

/* read the table: 1 GPT or MBR found, 0 none */
static int load(void)
{
    unsigned char m[SEC], h[SEC], *ents = malloc(NENT * ESZ);
    memset(p, 0, sizeof p);
    if (!ents || rd(0, m, SEC) < 0) { perror(disk); exit(1); }
    if (m[510] != 0x55 || m[511] != 0xaa) { free(ents); return 0; }
    int prot = 0;
    for (int i = 0; i < 4; i++) if (m[446 + 16 * i + 4] == 0xee) prot = 1;
    if (prot && rd(1, h, SEC) == 0 && !memcmp(h, "EFI PART", 8)) {
        unsigned long lba = le(h + 72, 8), cnt = le(h + 80, 4), esz = le(h + 84, 4);
        if (esz != ESZ || cnt > NENT || rd(lba, ents, (long)(cnt * ESZ)) < 0) {
            fprintf(stderr, "fdisk: %s: a GPT this fdisk does not read (entries of %lu bytes, %lu of them)\n", disk, esz, cnt);
            exit(1);
        }
        gpt = 1;
        nslots = NENT;
        memcpy(disk_guid, h + 56, 16);
        for (unsigned long i = 0; i < cnt; i++) {
            unsigned char *e = ents + i * ESZ;
            int any = 0;
            for (int k = 0; k < 16; k++) if (e[k]) any = 1;
            if (!any) continue;
            p[i].used = 1;
            memcpy(p[i].type, e, 16);
            memcpy(p[i].uniq, e + 16, 16);
            p[i].first = le(e + 32, 8);
            p[i].count = le(e + 40, 8) - p[i].first + 1;
            memcpy(p[i].name, e + 56, 72);
        }
    } else {
        nslots = 4;
        for (int i = 0; i < 4; i++) {
            unsigned char *e = m + 446 + 16 * i;
            if (!e[4]) continue;
            p[i].used = 1;
            p[i].mbrtype = e[4];
            p[i].first = le(e + 8, 4);
            p[i].count = le(e + 12, 4);
        }
    }
    free(ents);
    return 1;
}

static void protective_mbr(unsigned char *m)
{
    memset(m, 0, SEC);
    unsigned char *e = m + 446;
    e[2] = 2;                                 /* CHS of sector 1, as tools write it */
    e[4] = 0xee;
    e[5] = e[6] = e[7] = 0xff;
    put(e + 8, 1, 4);
    put(e + 12, nsec - 1 > 0xffffffffUL ? 0xffffffffUL : nsec - 1, 4);
    m[510] = 0x55;
    m[511] = 0xaa;
}

/* write the table back, both GPT copies or the MBR, then have the kernel read it */
static int store(void)
{
    unsigned char m[SEC];
    if (gpt) {
        unsigned char *ents = calloc(NENT, ESZ), h[SEC];
        if (!ents) { perror("fdisk"); return 1; }
        for (int i = 0; i < NENT; i++) {
            if (!p[i].used) continue;
            unsigned char *e = ents + i * ESZ;
            memcpy(e, p[i].type, 16);
            memcpy(e + 16, p[i].uniq, 16);
            put(e + 32, p[i].first, 8);
            put(e + 40, p[i].first + p[i].count - 1, 8);
            memcpy(e + 56, p[i].name, 72);
        }
        unsigned long ecrc = crc32(ents, NENT * ESZ);
        for (int backup = 0; backup < 2; backup++) {
            memset(h, 0, SEC);
            memcpy(h, "EFI PART", 8);
            put(h + 8, 0x10000, 4);               /* revision 1.0 */
            put(h + 12, 92, 4);
            put(h + 24, backup ? nsec - 1 : 1, 8);  /* this header */
            put(h + 32, backup ? 1 : nsec - 1, 8);  /* the other */
            put(h + 40, 2 + ESEC, 8);             /* first usable */
            put(h + 48, nsec - 2 - ESEC, 8);      /* last usable */
            memcpy(h + 56, disk_guid, 16);
            put(h + 72, backup ? nsec - 1 - ESEC : 2, 8);
            put(h + 80, NENT, 4);
            put(h + 84, ESZ, 4);
            put(h + 88, ecrc, 4);
            put(h + 16, crc32(h, 92), 4);
            if (wr(backup ? nsec - 1 - ESEC : 2, ents, NENT * ESZ) < 0 || wr(backup ? nsec - 1 : 1, h, SEC) < 0) {
                perror(disk);
                return 1;
            }
        }
        free(ents);
        protective_mbr(m);
    } else {
        if (rd(0, m, SEC) < 0) { perror(disk); return 1; }
        if (m[510] != 0x55 || m[511] != 0xaa) memset(m, 0, SEC);
        memset(m + 446, 0, 64);
        for (int i = 0; i < 4; i++) {
            if (!p[i].used) continue;
            unsigned char *e = m + 446 + 16 * i;
            e[1] = e[2] = e[3] = e[5] = e[6] = e[7] = 0xff;   /* no CHS: LBA only */
            e[4] = (unsigned char)p[i].mbrtype;
            put(e + 8, p[i].first, 4);
            put(e + 12, p[i].count, 4);
        }
        m[510] = 0x55;
        m[511] = 0xaa;
    }
    if (wr(0, m, SEC) < 0 || fsync(fd) < 0) { perror(disk); return 1; }
    if (ioctl(fd, BLKRRPART, 0) < 0) {
        if (errno == EBUSY) fprintf(stderr, "fdisk: a partition of %s is mounted: the new table counts from the next boot\n", disk);
        else perror("fdisk: re-reading the table");
    }
    return 0;
}

static const char *tname(struct part *q)
{
    if (gpt) {
        if (!memcmp(q->type, GUID_TFS, 16)) return "tfs";
        if (!memcmp(q->type, GUID_FAT, 16)) return "fat (basic data)";
        return 0;
    }
    switch (q->mbrtype) {
    case 0x83: return "tfs (type 83)";
    case 0x0b: case 0x0c: return "FAT32";
    case 0x06: case 0x0e: return "FAT16";
    case 0x05: case 0x0f: case 0x85: return "extended";
    }
    return "other";
}

static void size_str(unsigned long s, char *out)
{
    double mb = s / 2048.0;
    if (mb >= 10240) sprintf(out, "%.1fG", mb / 1024);
    else sprintf(out, "%.0fM", mb);
}

static int show(void)
{
    char sz[32], g[40];
    size_str(nsec, sz);
    printf("%s: %lu sectors of 512 bytes, %s, %s\n", disk, nsec, sz, gpt ? "GPT" : "MBR");
    printf("  #  start        sectors       size  type\n");
    for (int i = 0; i < nslots; i++) {
        if (!p[i].used) continue;
        size_str(p[i].count, sz);
        const char *t = tname(&p[i]);
        if (!t) guid_str(p[i].type, g);
        if (gpt) printf("  %-2d %-12lu %-13lu %5s  %s\n", i + 1, p[i].first, p[i].count, sz, t ? t : g);
        else printf("  %-2d %-12lu %-13lu %5s  %02x %s\n", i + 1, p[i].first, p[i].count, sz, p[i].mbrtype, t);
    }
    return 0;
}

/* the largest free run of whole MiB in the usable sectors: *first, its length */
static unsigned long gap(unsigned long *first)
{
    unsigned long lo = gpt ? 2 + ESEC : 1, hi = gpt ? nsec - 1 - ESEC : nsec;   /* usable: [lo, hi) */
    unsigned long at = (lo + ALIGN - 1) / ALIGN * ALIGN, best = 0, end = hi / ALIGN * ALIGN;
    while (at < end) {
        unsigned long next = end;
        int inside = 0;
        for (int i = 0; i < nslots; i++) {
            if (!p[i].used) continue;
            unsigned long f = p[i].first, e = f + p[i].count;
            if (f <= at && e > at) { at = (e + ALIGN - 1) / ALIGN * ALIGN; inside = 1; break; }
            if (f > at && f < next) next = f;
        }
        if (inside) continue;
        unsigned long lim = next / ALIGN * ALIGN;
        if (lim > at && lim - at > best) { best = lim - at; *first = at; }
        if (next >= end) break;
        at = next;
    }
    return best;
}

static int usage(void)
{
    fprintf(stderr, "usage: fdisk [-f] DISK [init [gpt|mbr] | add [SIZE] [tfs|fat|HEX] | del N]\n");
    return 2;
}

int main(int argc, char **argv)
{
    int force = 0, i = 1;
    if (i < argc && !strcmp(argv[i], "-f")) { force = 1; i++; }
    if (i >= argc) return usage();
    disk = argv[i++];
    const char *cmd = i < argc ? argv[i++] : 0;
    fd = open(disk, cmd ? O_RDWR : O_RDONLY);
    if (fd < 0) { perror(disk); return 1; }
    long bytes = lseek(fd, 0, SEEK_END);
    if (bytes <= 0) { perror(disk); return 1; }
    nsec = (unsigned long)bytes / SEC;
    if (nsec < 4 * ALIGN) { fprintf(stderr, "fdisk: %s is too small to partition\n", disk); return 1; }
    int have = load();
    if (!cmd) {
        if (!have) { printf("%s: %lu sectors, no partition table (fdisk %s init)\n", disk, nsec, disk); return 0; }
        return show();
    }
    if (!strcmp(cmd, "init")) {
        int want_gpt = 1;
        if (i < argc && !strcmp(argv[i], "mbr")) { want_gpt = 0; i++; }
        else if (i < argc && !strcmp(argv[i], "gpt")) i++;
        if (i != argc) return usage();
        for (int k = 0; have && k < nslots; k++)
            if (p[k].used && !force) { fprintf(stderr, "fdisk: %s has partitions (fdisk -f %s init drops them)\n", disk, disk); return 1; }
        if (!want_gpt && nsec > 0xffffffffUL) { fprintf(stderr, "fdisk: past 2 TiB an MBR cannot say it; use gpt\n"); return 1; }
        memset(p, 0, sizeof p);
        gpt = want_gpt;
        nslots = gpt ? NENT : 4;
        random_guid(disk_guid);
        if (store()) return 1;
        return show();
    }
    if (!have) { fprintf(stderr, "fdisk: %s has no partition table (fdisk %s init)\n", disk, disk); return 1; }
    if (!strcmp(cmd, "del")) {
        if (i + 1 != argc) return usage();
        int n = atoi(argv[i]);
        if (n < 1 || n > nslots || !p[n - 1].used) { fprintf(stderr, "fdisk: no partition %s\n", argv[i]); return 1; }
        memset(&p[n - 1], 0, sizeof p[0]);
        if (store()) return 1;
        return show();
    }
    if (!strcmp(cmd, "add")) {
        unsigned long want = 0;
        int fat = 0, mbrtype = 0x83;
        for (; i < argc; i++) {
            char *e;
            size_t n = strlen(argv[i]);
            if (!strcmp(argv[i], "tfs")) { fat = 0; mbrtype = 0x83; }
            else if (!strcmp(argv[i], "fat")) { fat = 1; mbrtype = 0x0c; }
            else if (argv[i][0] >= '0' && argv[i][0] <= '9' && n > 1 && strchr("MmGg", argv[i][n - 1])) {
                double v = strtod(argv[i], &e);
                want = (unsigned long)(v * ((*e == 'G' || *e == 'g') ? 2097152.0 : 2048.0));
                want = (want + ALIGN - 1) / ALIGN * ALIGN;
            } else if (!gpt && (mbrtype = (int)strtol(argv[i], &e, 16)) > 0 && mbrtype < 256 && !*e) ;
            else return usage();
        }
        int slot = -1;
        for (int k = 0; k < nslots && slot < 0; k++) if (!p[k].used) slot = k;
        if (slot < 0) { fprintf(stderr, "fdisk: all %d partitions are taken\n", nslots); return 1; }
        unsigned long first = 0, room = gap(&first);
        if (!room) { fprintf(stderr, "fdisk: no free space on %s\n", disk); return 1; }
        if (!want) want = room;
        if (want > room) { fprintf(stderr, "fdisk: the largest free space is %lu MiB\n", room / ALIGN); return 1; }
        if (!gpt && first + want > 0xffffffffUL) { fprintf(stderr, "fdisk: past 2 TiB: an MBR cannot say it\n"); return 1; }
        struct part *q = &p[slot];
        memset(q, 0, sizeof *q);
        q->used = 1;
        q->first = first;
        q->count = want;
        q->mbrtype = mbrtype;
        memcpy(q->type, fat ? GUID_FAT : GUID_TFS, 16);
        random_guid(q->uniq);
        const char *nm = fat ? "boot" : "trinix";
        for (int k = 0; nm[k]; k++) q->name[2 * k] = (unsigned char)nm[k];   /* UTF-16LE */
        if (store()) return 1;
        return show();
    }
    (void)force;
    return usage();
}
