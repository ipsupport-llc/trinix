/* bootfat - files on a board's boot partition, a FAT16 or FAT32
 * filesystem: what U-Boot loads the kernel from (bootfat(8)).
 *
 *   bootfat [-f DEV] ls
 *   bootfat [-f DEV] get NAME FILE
 *   bootfat [-f DEV] put [-k] NAME FILE
 *   bootfat [-f DEV] rm NAME
 *   bootfat [-f DEV] touch NAME
 *
 * DEV is the first partition of the disk the root is on (/proc/mounts:
 * /dev/nvme0n1p2 on / gives /dev/nvme0n1p1; mmcblk1p2 gives mmcblk1p1;
 * where the root is no such partition, /dev/mmcblk1p1) unless -f or
 * $BOOTFAT_DEV names a device or an
 * image file (sysupdate and the bootfat service use the default). NAME
 * is a file in the root directory, matched without regard to case: its
 * 8.3 name, or for get, rm and touch also its long name (a vf2.dtb that
 * macOS wrote has the short name VF2~1.DTB). put writes 8.3 names only.
 *
 * put writes the new contents to free clusters and chains them before
 * any directory entry changes, so a power loss leaves the old file whole.
 * With -k the old file stays as NAME.OLD (NAME must have no extension):
 * the new entry is made after the old one, the old one is then renamed in
 * a single sector write, and until that write a reader that takes the
 * first match (U-Boot does) still finds the old file. The data are read
 * back and compared before the directory changes. Long-name entries of a
 * renamed or removed file are removed with it. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>

static int fd;
static const char *dev = "/dev/mmcblk1p1";
static long bps, spc, rsvd, nfats, fatsz, rootents, totsec, root_clus, fsinfo;
static long first_data, nclusters, fat32, rootsec0, rootsecs;
static unsigned char *fat;          /* the first FAT, in memory */
static char *fatdirty;              /* per FAT sector */
static unsigned char *dir;          /* the root directory, in memory */
static long dirbytes, *dirsec;      /* its sectors on the device */
static long ndirsec;

static void die(const char *msg)
{
    fprintf(stderr, "bootfat: %s\n", msg);
    exit(1);
}

static void io(long sector, void *buf, long n, int write_)
{
#ifdef BOOTFAT_TRACE                    /* the bootfat suite's power-loss check: every write, in order */
    if (write_ && getenv("BOOTFAT_TRACE")) {   /* offset, length, then the bytes themselves */
        FILE *t = fopen(getenv("BOOTFAT_TRACE"), "a");
        if (t) { fprintf(t, "%ld %ld\n", sector * bps, n); fwrite(buf, 1, n, t); fclose(t); }
    }
#endif
    if (lseek(fd, sector * bps, SEEK_SET) < 0) die("seek failed");
    long done = 0;
    while (done < n) {
        long k = write_ ? write(fd, (char *)buf + done, n - done) : read(fd, (char *)buf + done, n - done);
        if (k <= 0) die(write_ ? "write failed" : "read failed (is it a FAT partition?)");
        done += k;
    }
}

static long le16(const unsigned char *p) { return p[0] | p[1] << 8; }
static long le32(const unsigned char *p) { return (long)(p[0] | p[1] << 8 | p[2] << 16) | (long)p[3] << 24; }
static void put16(unsigned char *p, long v) { p[0] = v & 255; p[1] = v >> 8 & 255; }
static void put32(unsigned char *p, long v) { put16(p, v & 65535); put16(p + 2, v >> 16 & 65535); }

static long clus_sector(long c) { return first_data + (c - 2) * spc; }

static long fat_get(long c)
{
    return fat32 ? le32(fat + 4 * c) & 0x0FFFFFFF : le16(fat + 2 * c);
}

static void fat_set(long c, long v)
{
    long off = fat32 ? 4 * c : 2 * c;
    if (fat32) put32(fat + off, (le32(fat + off) & 0xF0000000L) | (v & 0x0FFFFFFF));
    else put16(fat + off, v);
    fatdirty[off / bps] = 1;
}

static int is_end(long v) { return fat32 ? v >= 0x0FFFFFF8 : v >= 0xFFF8; }

static void fat_flush(void)
{
    for (long s = 0; s < fatsz; s++) {
        if (!fatdirty[s]) continue;
        for (long k = 0; k < nfats; k++) io(rsvd + k * fatsz + s, fat + s * bps, bps, 1);
        fatdirty[s] = 0;
    }
    if (fat32 && fsinfo > 0 && fsinfo < rsvd) {    /* the free count is no longer known */
        unsigned char sec[4096];
        io(fsinfo, sec, bps, 0);
        if (le32(sec) == 0x41615252L && le32(sec + 484) == 0x61417272L) {
            put32(sec + 488, 0xFFFFFFFFL);
            put32(sec + 492, 0xFFFFFFFFL);
            io(fsinfo, sec, bps, 1);
        }
    }
    if (fsync(fd) < 0) die("the device did not take a FAT write (fsync)");
}

static void open_fs(int rw)
{
    unsigned char b[4096];
    fd = open((char *)dev, rw ? O_RDWR : O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "bootfat: %s: %s\n", dev, strerror(errno));
        exit(1);
    }
    if (lseek(fd, 0, SEEK_SET) < 0 || read(fd, b, 512) != 512) die("cannot read the boot sector");
    bps = le16(b + 11);
    spc = b[13];
    rsvd = le16(b + 14);
    nfats = b[16];
    rootents = le16(b + 17);
    totsec = le16(b + 19) ? le16(b + 19) : le32(b + 32);
    fatsz = le16(b + 22) ? le16(b + 22) : le32(b + 36);
    if (b[510] != 0x55 || b[511] != 0xAA || (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) ||
        !spc || (spc & (spc - 1)) || !rsvd || !nfats || nfats > 4 || !fatsz || !totsec)
        die("not a FAT filesystem");
    rootsecs = (rootents * 32 + bps - 1) / bps;
    first_data = rsvd + nfats * fatsz + rootsecs;
    nclusters = (totsec - first_data) / spc;
    if (nclusters < 4085) die("FAT12 is not supported");
    fat32 = nclusters >= 65525;
    root_clus = fat32 ? le32(b + 44) : 0;
    fsinfo = fat32 ? le16(b + 48) : 0;
    if (fat32 && (le16(b + 40) & 0x80)) die("the FAT copies are not mirrored (BPB_ExtFlags): not supported");
    long devsize = lseek(fd, 0, SEEK_END);
    if (devsize > 0 && totsec * bps > devsize) die("the filesystem is larger than the device");
    if (rw && flock(fd, LOCK_EX) < 0 && errno != ENOSYS && errno != EINVAL) die("cannot lock the device");
    rootsec0 = rsvd + nfats * fatsz;
    if ((fat32 ? 4 : 2) * (nclusters + 2) > fatsz * bps) die("the FAT is too small for the clusters");
    fat = malloc(fatsz * bps);
    fatdirty = calloc(fatsz, 1);
    if (!fat || !fatdirty) die("out of memory");
    io(rsvd, fat, fatsz * bps, 0);
    /* the root directory: a fixed region (FAT16) or a cluster chain (FAT32) */
    long cap = 64;
    dirsec = malloc(cap * sizeof(long));
    ndirsec = 0;
    if (!fat32) {
        for (long s = 0; s < rootsecs; s++) {
            if (ndirsec == cap) dirsec = realloc(dirsec, (cap *= 2) * sizeof(long));
            dirsec[ndirsec++] = rootsec0 + s;
        }
    } else {
        long c = root_clus, guard = 0;
        while (c >= 2 && c < nclusters + 2 && !is_end(c) && guard++ < nclusters) {
            for (long s = 0; s < spc; s++) {
                if (ndirsec == cap) dirsec = realloc(dirsec, (cap *= 2) * sizeof(long));
                dirsec[ndirsec++] = clus_sector(c) + s;
            }
            c = fat_get(c);
            if (is_end(c)) break;
        }
    }
    if (!dirsec || !ndirsec) die("no root directory");
    dirbytes = ndirsec * bps;
    dir = malloc(dirbytes);
    if (!dir) die("out of memory");
    for (long i = 0; i < ndirsec; i++) io(dirsec[i], dir + i * bps, bps, 0);
}

static void dir_write_entry(long i)     /* the sector holding entry i */
{
    long s = i * 32 / bps;
    io(dirsec[s], dir + s * bps, bps, 1);
    if (fsync(fd) < 0) die("the device did not take a directory write (fsync)");
}

/* NAME as the 11 bytes of a short entry; 0 if it is not a valid 8.3 name */
static int short_name(const char *name, unsigned char out[11])
{
    memset(out, ' ', 11);
    const char *dot = strrchr(name, '.');
    long base = dot ? dot - name : (long)strlen(name), ext = dot ? (long)strlen(dot + 1) : 0;
    if (base < 1 || base > 8 || ext > 3 || (dot && !ext)) return 0;
    for (long i = 0; i < base + (dot ? 1 + ext : 0); i++) {
        char c = name[i];
        if (i == base) continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c <= ' ' || c >= 127 || strchr("\"*+,./:;<=>?[\\]|", c)) return 0;
        if (i < base) out[i] = c; else out[8 + i - base - 1] = c;
    }
    return 1;
}

static long find(const unsigned char sn[11])
{
    for (long i = 0; i * 32 < dirbytes; i++) {
        unsigned char *e = dir + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08)) continue;
        if (!memcmp(e, sn, 11)) {
            if (e[11] & 0x10) die("that name is a directory");
            return i;
        }
    }
    return -1;
}

/* the long name (VFAT) of short entry i, if it has one in ASCII: its
 * entries come before it, the last part first */
static int long_name(long i, char *out, long max)
{
    long n = 0;
    for (long j = i - 1, seq = 1; j >= 0; j--, seq++) {
        unsigned char *e = dir + j * 32;
        if (e[11] != 0x0F || e[0] == 0xE5 || (e[0] & 0x1f) != seq) return 0;
        static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
        for (int k = 0; k < 13; k++) {
            unsigned int c = e[at[k]] | e[at[k] + 1] << 8;
            if (c == 0 || c == 0xffff) break;
            if (c >= 128 || n + 1 >= max) return 0;
            out[n++] = (char)c;
        }
        if (e[0] & 0x40) { out[n] = 0; return n > 0; }
    }
    return 0;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

/* NAME as a short entry's 11 bytes: its 8.3 form, or the short name of
 * the file whose long name it is (macOS gives vf2.dtb the short name
 * VF2~1.DTB). 1 found by its long name, 0 an 8.3 name, -1 neither. */
static int resolve(const char *name, unsigned char sn[11])
{
    char ln[256];
    if (short_name(name, sn) && find(sn) >= 0) return 0;
    for (long i = 0; i * 32 < dirbytes; i++) {
        unsigned char *e = dir + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08)) continue;
        if (long_name(i, ln, sizeof ln) && same_name(ln, name)) {
            if (e[11] & 0x10) die("that name is a directory");
            memcpy(sn, e, 11);
            return 1;
        }
    }
    return short_name(name, sn) ? 0 : -1;
}

static long first_cluster(const unsigned char *e) { return le16(e + 26) | (fat32 ? le16(e + 20) << 16 : 0); }

static void free_chain(long c)
{
    long guard = 0;
    while (c >= 2 && c < nclusters + 2 && guard++ < nclusters) {
        long next = fat_get(c);
        fat_set(c, 0);
        if (is_end(next) || next < 2) break;
        c = next;
    }
}

/* entry i and the long-name entries just before it, marked deleted in
 * memory (the caller writes the sectors) */
static void drop_long_names(long i)
{
    for (long j = i - 1; j >= 0 && dir[j * 32 + 11] == 0x0F && dir[j * 32] != 0xE5; j--) {
        dir[j * 32] = 0xE5;
        dir_write_entry(j);
    }
}

/* the entries named sn after the first: a put -k cut between making its
 * new entry (after the old one) and renaming the old one leaves two. A
 * reader takes the first, so the later ones go unseen before a command
 * changes that name; otherwise a rename or removal of the first would
 * bring the cut one forward. */
static void drop_shadowed(const unsigned char sn[11])
{
    long first = find(sn), n = 0;
    if (first < 0) return;
    for (long i = first + 1; i * 32 < dirbytes; i++) {
        unsigned char *e = dir + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08) || memcmp(e, sn, 11)) continue;
        long c = first_cluster(e);
        e[0] = 0xE5;
        dir_write_entry(i);
        drop_long_names(i);
        if (c >= 2) free_chain(c);
        n++;
    }
    if (n) fat_flush();
}

/* a free directory slot (after `after` when there is one): a deleted
 * entry, or the end marker, whose place the next entry then takes as
 * the new end so that nothing stale past it shows */
static long free_slot(long after)
{
    for (long pass = 0; pass < 2; pass++)
        for (long i = pass ? 0 : after + 1; i * 32 < dirbytes; i++) {
            unsigned char *e = dir + i * 32;
            if (e[0] == 0xE5) return i;
            if (e[0] == 0) {
                if ((i + 1) * 32 < dirbytes && dir[(i + 1) * 32] != 0) {
                    dir[(i + 1) * 32] = 0;
                    dir_write_entry(i + 1);
                }
                return i;
            }
        }
    die("the root directory is full");
    return -1;
}

static void stamp(unsigned char *e)
{
    time_t now = time(0);
    struct tm *t = gmtime(&now);
    long date = 0x21, tm = 0;           /* 1980-01-01 when the clock is unknown */
    if (t && t->tm_year >= 80) {
        date = (t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 | t->tm_mday;
        tm = t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2;
    }
    put16(e + 14, tm); put16(e + 16, date); put16(e + 18, date);
    put16(e + 22, tm); put16(e + 24, date);
}

static void make_entry(long i, const unsigned char sn[11], long clus, long size)
{
    unsigned char *e = dir + i * 32;
    memset(e, 0, 32);
    memcpy(e, sn, 11);
    e[11] = 0x20;                       /* archive */
    stamp(e);
    put16(e + 20, fat32 ? clus >> 16 : 0);
    put16(e + 26, clus & 65535);
    put32(e + 28, size);
}

static unsigned char *slurp(const char *path, long *n)
{
    struct stat st;
    if (stat((char *)path, &st) < 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "bootfat: %s: not a regular file\n", path);
        exit(1);
    }
    FILE *f = fopen((char *)path, "r");
    if (!f) { fprintf(stderr, "bootfat: %s: %s\n", path, strerror(errno)); exit(1); }
    long cap = 1 << 20, len = 0;
    unsigned char *p = malloc(cap);
    int c;
    while (p && (c = getc(f)) != EOF) {
        if (len == cap) p = realloc(p, cap *= 2);
        if (p) p[len++] = c;
    }
    int bad = ferror(f);
    fclose(f);
    if (!p) die("out of memory");
    if (bad) die("the source could not be read");
    if (len > 0xFFFFFFFFL) die("a FAT file is at most 4 GiB");
    *n = len;
    return p;
}

static void cmd_put(const char *name, const char *path, int keep)
{
    unsigned char sn[11], old[11];
    if (resolve(name, sn) > 0)
        die("NAME is the long name of a file with another short name; a put would drop the long name U-Boot finds it by");
    if (!short_name(name, sn)) die("NAME must be an 8.3 name");
    if (keep) {
        if (sn[8] != ' ') die("-k needs a NAME without an extension");
        memcpy(old, sn, 11);
        memcpy(old + 8, "OLD", 3);
    }
    long size;
    unsigned char *data = slurp(path, &size);
    drop_shadowed(sn);
    if (keep) drop_shadowed(old);
    long cur = find(sn), o = keep ? find(old) : -1;
    /* the directory slot first: a full directory fails before anything is written */
    long slot = cur >= 0 && !keep ? cur : free_slot(cur >= 0 ? cur : -1);
    long cbytes = spc * bps, need = (size + cbytes - 1) / cbytes;
    /* the clusters, from free ones only; nothing points at them yet */
    long *cl = malloc((need + 1) * sizeof(long)), got = 0;
    if (!cl) die("out of memory");
    for (long c = 2; got < need && c < nclusters + 2; c++) if (fat_get(c) == 0) cl[got++] = c;
    if (got < need) die("not enough free space on the boot partition");
    unsigned char *buf = malloc(cbytes), *back = malloc(cbytes);
    if (!buf || !back) die("out of memory");
    for (long k = 0; k < need; k++) {
        long n = size - k * cbytes < cbytes ? size - k * cbytes : cbytes;
        memset(buf, 0, cbytes);
        memcpy(buf, data + k * cbytes, n);
        io(clus_sector(cl[k]), buf, cbytes, 1);
    }
    if (fsync(fd) < 0) die("the device did not take the data (fsync)");
    for (long k = 0; k < need; k++) {   /* read back before the directory changes */
        long n = size - k * cbytes < cbytes ? size - k * cbytes : cbytes;
        io(clus_sector(cl[k]), back, cbytes, 0);
        if (memcmp(back, data + k * cbytes, n)) die("the data did not read back the same: nothing was changed");
    }
    for (long k = 0; k < need; k++) fat_set(cl[k], k + 1 < need ? cl[k + 1] : (fat32 ? 0x0FFFFFFF : 0xFFFF));
    fat_flush();
    long oldclus = -1, freeclus = -1;
    if (o >= 0) {                       /* the previous NAME.OLD goes */
        oldclus = first_cluster(dir + o * 32);
        dir[o * 32] = 0xE5;
        dir_write_entry(o);
        drop_long_names(o);
    }
    if (cur >= 0 && keep) {
        /* U-Boot takes the first entry of a name. A new entry after the
         * old one is made first and found only once the old one is
         * renamed (one sector write); one before it is made after the
         * rename, and a cut between the two leaves only NAME.OLD, which
         * the documented boot commands load next. */
        if (slot > cur) {
            make_entry(slot, sn, need ? cl[0] : 0, size);
            dir_write_entry(slot);
            memcpy(dir + cur * 32, old, 11);
            dir_write_entry(cur);
        } else {
            memcpy(dir + cur * 32, old, 11);
            dir_write_entry(cur);
            make_entry(slot, sn, need ? cl[0] : 0, size);
            dir_write_entry(slot);
        }
        drop_long_names(cur);
    } else if (cur >= 0) {
        freeclus = first_cluster(dir + cur * 32);
        make_entry(cur, sn, need ? cl[0] : 0, size);
        dir_write_entry(cur);
        drop_long_names(cur);
    } else {
        make_entry(slot, sn, need ? cl[0] : 0, size);
        dir_write_entry(slot);
    }
    if (oldclus >= 2) free_chain(oldclus);
    if (freeclus >= 2) free_chain(freeclus);
    fat_flush();
}

static void cmd_get(const char *name, const char *path)
{
    unsigned char sn[11];
    if (resolve(name, sn) < 0) die("no such file");
    long i = find(sn);
    if (i < 0) die("no such file");
    long size = le32(dir + i * 32 + 28), c = first_cluster(dir + i * 32), cbytes = spc * bps, left = size;
    FILE *f = fopen((char *)path, "w");
    if (!f) { fprintf(stderr, "bootfat: %s: %s\n", path, strerror(errno)); exit(1); }
    unsigned char *buf = malloc(cbytes);
    long guard = 0;
    while (left > 0 && c >= 2 && c < nclusters + 2 && guard++ < nclusters) {
        io(clus_sector(c), buf, cbytes, 0);
        long n = left < cbytes ? left : cbytes;
        if ((long)fwrite(buf, 1, n, f) != n) die("cannot write the file");
        left -= n;
        c = fat_get(c);
    }
    if (fclose(f) != 0 || left > 0) die("the file is shorter than its directory entry says");
}

static void cmd_rm(const char *name)
{
    unsigned char sn[11];
    if (resolve(name, sn) < 0) die("no such file");
    drop_shadowed(sn);
    long i = find(sn);
    if (i < 0) die("no such file");
    long c = first_cluster(dir + i * 32);
    dir[i * 32] = 0xE5;
    dir_write_entry(i);
    drop_long_names(i);
    if (c >= 2) free_chain(c);
    fat_flush();
}

static void cmd_touch(const char *name)
{
    unsigned char sn[11];
    if (resolve(name, sn) < 0) die("NAME must be an 8.3 name");
    if (find(sn) >= 0) return;
    long slot = free_slot(-1);
    make_entry(slot, sn, 0, 0);
    dir_write_entry(slot);
}

static void cmd_ls(void)
{
    for (long i = 0; i * 32 < dirbytes; i++) {
        unsigned char *e = dir + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08)) continue;
        char n[13];
        long k = 0;
        for (int j = 0; j < 8 && e[j] != ' '; j++) n[k++] = e[j];
        if (e[8] != ' ') {
            n[k++] = '.';
            for (int j = 8; j < 11 && e[j] != ' '; j++) n[k++] = e[j];
        }
        n[k] = 0;
        printf("%10ld %s%s\n", le32(e + 28), n, (e[11] & 0x10) ? "/" : "");
    }
}

static void usage(void)
{
    fprintf(stderr, "usage: bootfat [-f DEV] ls | get NAME FILE | put [-k] NAME FILE | rm NAME | touch NAME\n");
    exit(2);
}

/* the root's disk's partition 1, from /proc/mounts: into dev, or nothing */
static void root_boot_partition(void)
{
    static char out[72];                       /* d (63) and the "1" */
    char ln[256], d[64], dir[128];
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return;
    while (fgets(ln, sizeof ln, f))
        if (sscanf(ln, "%63s %127s", d, dir) == 2 && !strcmp(dir, "/")) {
            size_t n = strlen(d);
            if (strncmp(d, "/dev/", 5) || n < 7 || d[n - 1] < '0' || d[n - 1] > '9') break;
            while (n > 5 && d[n - 1] >= '0' && d[n - 1] <= '9') n--;   /* the partition's number */
            if (n == 5) break;
            d[n] = 0;                                  /* nvme0n1p, mmcblk1p, sda */
            if (d[n - 1] == 'p' && n > 6 && d[n - 2] >= '0' && d[n - 2] <= '9') ;   /* ...p then 1 */
            else if (d[n - 1] >= 'a' && d[n - 1] <= 'z' && strncmp(d + 5, "sd", 2)) break;   /* not a partition name */
            snprintf(out, sizeof out, "%s1", d);
            dev = out;
            break;
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    int i = 1;
    root_boot_partition();
    if (getenv("BOOTFAT_DEV") && *getenv("BOOTFAT_DEV")) dev = getenv("BOOTFAT_DEV");
    if (i + 1 < argc && !strcmp(argv[i], "-f")) { dev = argv[i + 1]; i += 2; }
    if (i >= argc) usage();
    char *cmd = argv[i++];
    if (!strcmp(cmd, "ls") && i == argc) { open_fs(0); cmd_ls(); return 0; }
    if (!strcmp(cmd, "get") && i + 2 == argc) { open_fs(0); cmd_get(argv[i], argv[i + 1]); return 0; }
    if (!strcmp(cmd, "rm") && i + 1 == argc) { open_fs(1); cmd_rm(argv[i]); return 0; }
    if (!strcmp(cmd, "touch") && i + 1 == argc) { open_fs(1); cmd_touch(argv[i]); return 0; }
    if (!strcmp(cmd, "put")) {
        int keep = 0;
        if (i < argc && !strcmp(argv[i], "-k")) { keep = 1; i++; }
        if (i + 2 != argc) usage();
        open_fs(1);
        cmd_put(argv[i], argv[i + 1], keep);
        return 0;
    }
    usage();
    return 2;
}
