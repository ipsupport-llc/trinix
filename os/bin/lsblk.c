/* lsblk - the disks and their partitions as a tree, from
 * /proc/partitions (whose minor numbers are the kernel's own: names,
 * not numbers, say what a partition belongs to).
 *
 *   lsblk [-f] [-n]
 *
 * NAME, SIZE (KiB, MiB...), TYPE (disk or part), MOUNTPOINT (from
 * /proc/mounts). -f adds FSTYPE and LABEL: tfs for a TFS superblock,
 * vfat for a FAT boot sector, a FAT's volume label; empty otherwise.
 * The first sectors of a device are root's only: another user sees
 * what /proc tells and empty FSTYPE and LABEL columns.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define NMAX 64

struct dev {
    char name[64], fstype[8], label[16], mount[128];
    long kib;
    int part;                           /* a partition of another entry */
};

static struct dev d[NMAX];
static int nd;

static long le16(const unsigned char *p) { return p[0] | p[1] << 8; }
static long le32(const unsigned char *p) { return (long)le16(p) | (long)le16(p + 2) << 16; }

/* the longest entry that is a proper prefix of name: its disk */
static int disk_of(const char *name)
{
    int best = -1;
    size_t n = strlen(name);
    for (int i = 0; i < nd; i++) {
        size_t k = strlen(d[i].name);
        if (k && k < n && !strncmp(name, d[i].name, k) && (best < 0 || k > strlen(d[best].name))) best = i;
    }
    return best;
}

/* a partition's FSTYPE and LABEL from its first sectors; the device
 * opens for root only, so empty columns are what others get */
static void sniff(struct dev *e)
{
    char path[80];
    snprintf(path, sizeof path, "/dev/%s", e->name);
    int f = open(path, O_RDONLY);
    if (f < 0) return;
    unsigned char b[512];
    if (read(f, b, 512) == 512 && b[510] == 0x55 && b[511] == 0xAA) {
        long bps = le16(b + 11), spc = b[13];
        if ((bps == 512 || bps == 1024 || bps == 2048 || bps == 4096) && spc && !(spc & (spc - 1)) &&
            (!memcmp(b + 54, "FAT", 3) || !memcmp(b + 82, "FAT", 3))) {
            strcpy(e->fstype, "vfat");
            long at = b[54] == 'F' ? 43 : 71;             /* FAT16's label, FAT32's */
            memcpy(e->label, b + at, 11);
            e->label[11] = 0;
            for (int i = 10; i >= 0 && e->label[i] == ' '; i--) e->label[i] = 0;
            if (!strcmp(e->label, "NO NAME")) e->label[0] = 0;
        }
    }
    if (!e->fstype[0]) {
        unsigned char w[8];
        if (lseek(f, 257 * 4096, SEEK_SET) >= 0 && read(f, w, 8) == 8 && le32(w) == 0x39534654)
            strcpy(e->fstype, "tfs");                     /* "TFS9", the binary TFS's magic */
    }
    close(f);
}

static void size_str(long kib, char *out)
{
    const char *u = "KMGT";
    double v = kib;
    int k = 0;
    while (v >= 1024 && u[k + 1]) { v /= 1024; k++; }
    if (v < 10 && v != (long)v) sprintf(out, "%.1f%c", v, u[k]);
    else sprintf(out, "%ld%c", (long)(v + 0.5), u[k]);
}

static void mounts(void)
{
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return;
    char ln[256], dev[80], dir[128];
    while (fgets(ln, sizeof ln, f)) {
        if (sscanf(ln, "%79s %127s", dev, dir) != 2 || strncmp(dev, "/dev/", 5)) continue;
        for (int i = 0; i < nd; i++)
            if (!strcmp(d[i].name, dev + 5)) strcpy(d[i].mount, dir);
    }
    fclose(f);
}

static void row(struct dev *e, int indent, int fst)
{
    char sz[16], nm[80];
    snprintf(nm, sizeof nm, "%*s%s", indent, "", e->name);
    size_str(e->kib, sz);
    if (fst) printf("%-18s %7s %-4s %-5s %-11s %s\n", nm, sz, e->part ? "part" : "disk",
                    e->fstype, e->label, e->mount);
    else printf("%-18s %7s %-4s %s\n", nm, sz, e->part ? "part" : "disk", e->mount);
}

int main(int argc, char **argv)
{
    int fst = 0, hdr = 1, c;
    while ((c = getopt(argc, argv, "fn")) != -1) {
        if (c == 'f') fst = 1;
        else if (c == 'n') hdr = 0;
        else { fprintf(stderr, "usage: lsblk [-f] [-n]\n"); return 2; }
    }
    FILE *f = fopen("/proc/partitions", "r");
    if (!f) { perror("lsblk: /proc/partitions"); return 1; }
    char ln[256];
    while (fgets(ln, sizeof ln, f)) {
        long mj, mn, kib;
        char nm[64];
        if (sscanf(ln, " %ld %ld %ld %63s", &mj, &mn, &kib, nm) != 4 || nd == NMAX) continue;
        strcpy(d[nd].name, nm);
        d[nd].kib = kib;
        nd++;
    }
    fclose(f);
    for (int i = 0; i < nd; i++) d[i].part = disk_of(d[i].name) >= 0;
    mounts();
    if (fst) for (int i = 0; i < nd; i++) sniff(&d[i]);
    if (hdr) {
        if (fst) printf("%-18s %7s %-4s %-5s %-11s %s\n", "NAME", "SIZE", "TYPE", "FSTYPE", "LABEL", "MOUNTPOINT");
        else printf("%-18s %7s %-4s %s\n", "NAME", "SIZE", "TYPE", "MOUNTPOINT");
    }
    for (int i = 0; i < nd; i++) {
        if (d[i].part) continue;
        row(&d[i], 0, fst);
        for (int k = 0; k < nd; k++) if (d[k].part && disk_of(d[k].name) == i) row(&d[k], 2, fst);
    }
    return 0;
}
