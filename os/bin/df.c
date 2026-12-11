/* df [-h] [-i] [path ...] - free space on the mounted file systems.
 * Sizes are in file system blocks (2187 trytes on trivm, 4096 bytes on
 * a binary machine); -h shows trytes or bytes with k/M suffixes (kT,
 * MT; kB, MB), -i inodes instead of blocks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>

#ifdef __trivm__
#define U "T"
#define BLKS "2187T-blks"
#else
#define U "B"
#define BLKS "4096B-blks"
#endif

static int human, inodes;

static void size(char *out, unsigned long blocks, unsigned long bsize)
{
    double t = (double)blocks * bsize;
    if (!human) { sprintf(out, "%lu", blocks); return; }
    if (t >= 1e6) sprintf(out, "%.1fM" U, t / 1e6);
    else if (t >= 1e3) sprintf(out, "%.1fk" U, t / 1e3);
    else sprintf(out, "%.0f" U, t);
}

static void line(char *fs, char *mnt)
{
    struct statvfs st;
    char a[32], b[32], c[32];
    if (statvfs(mnt, &st) < 0) { perror(mnt); return; }
    if (!strcmp(fs, "proc") || !strcmp(fs, "devfs")) { printf("%-12s %9s %9s %9s %5s %s\n", fs, "0", "0", "0", "-", mnt); return; }
    unsigned long total = inodes ? st.f_files : st.f_blocks;
    unsigned long avail = inodes ? st.f_ffree : st.f_bavail;
    unsigned long used = total - avail;
    if (inodes) { sprintf(a, "%lu", total); sprintf(b, "%lu", used); sprintf(c, "%lu", avail); }
    else { size(a, total, st.f_bsize); size(b, used, st.f_bsize); size(c, avail, st.f_bsize); }
    printf("%-12s %9s %9s %9s %4lu%% %s\n", fs, a, b, c, total ? (used * 100 + total - 1) / total : 0, mnt);
}

int main(int argc, char **argv)
{
    int i, paths = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h")) human = 1;
        else if (!strcmp(argv[i], "-i")) inodes = 1;
        else if (argv[i][0] == '-') { fprintf(stderr, "usage: df [-h] [-i] [path ...]\n"); return 2; }
        else paths++;
    }
    printf("%-12s %9s %9s %9s %5s %s\n", "Filesystem", inodes ? "Inodes" : human ? "Size" : BLKS,
           inodes ? "IUsed" : "Used", inodes ? "IFree" : "Avail", inodes ? "IUse%" : "Use%", "Mounted on");
    static char devs[16][64], mnts[16][128];
    int n = 0;
    FILE *f = fopen("/proc/mounts", "r");
    char ln[256];
    while (f && n < 16 && fgets(ln, sizeof ln, f))
        if (sscanf(ln, "%63s %127s", devs[n], mnts[n]) == 2) n++;
    if (f) fclose(f);
    if (!n) { strcpy(devs[0], "/dev/disk"); strcpy(mnts[0], "/"); n = 1; }
    if (!paths) {
        for (i = 0; i < n; i++) line(devs[i], mnts[i]);
        return 0;
    }
    for (i = 1; i < argc; i++) {                  /* each path: the mount it is under (the longest match) */
        if (argv[i][0] == '-') continue;
        char full[1024], *r = realpath(argv[i], full);
        int best = -1;
        size_t bl = 0;
        for (int k = 0; r && k < n; k++) {
            size_t ml = strlen(mnts[k]);
            if (!strncmp(full, mnts[k], ml) && (ml == 1 || full[ml] == '/' || !full[ml]) && ml >= bl) { best = k; bl = ml; }
        }
        if (best < 0) { perror(argv[i]); continue; }
        line(devs[best], argv[i]);
    }
    return 0;
}
