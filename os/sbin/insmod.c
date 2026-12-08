/* insmod MODULE - load a kernel module (os/kernel/module.c).
 *
 * MODULE is a path to an object, or a name looked up as
 * /lib/modules/NAME.o. The module is linked here against the running
 * kernel's symbols, at the address the kernel gives it: tld -r -b BASE
 * -K KMAP -e mod_init. KMAP is /boot/kernel.<slot>.map for the kernel
 * slot the running kernel came from (kinstall writes it), else
 * /boot/kernel.map. A map whose image does not end where the running
 * kernel's does (kernel.image_end) is another kernel's, and a module
 * linked against it would call into the wrong places: insmod refuses
 * it. The kernel then copies the image in and calls mod_init; rmmod
 * calls mod_exit.
 *
 * The image: on trivm a TRX file (its header gives the entry and the
 * size); on riscv64 tld -r writes the raw bytes from BASE, and the map
 * gives mod_init. The first link only measures the image; on riscv64
 * it is made near the kernel (RAM_BASE), as a module's calls into the
 * kernel (AUIPC + JALR) reach only 2 GiB either way.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/wait.h>
#include <trinix.h>

#ifdef __trivm__
#define FIRST_BASE 0L
#define HEADER 24                      /* the TRX header, in trytes */
#else
#define FIRST_BASE 0x80000000L
#define HEADER 0
#endif

static char obj[256], name[16], trx[64], map[64], kmap[64] = "/boot/kernel.map";
static long symbol(char *want);

static int link_at(long base)
{
    char b[32];
    int st;
    snprintf(b, sizeof b, "%ld", base);
    int p = fork();
    if (p == 0) {
        execl("/bin/tld", "tld", "-r", "-s", "-b", b, "-K", kmap, "-e", "mod_init",
              "-M", map, "-o", trx, obj, (char *)0);
        _exit(127);
    }
    if (p < 0 || waitpid(p, &st, 0) < 0 || st != 0) return -1;
    return 0;
}

/* the linked image: its entry and its length (trytes or bytes) */
static int header(long *entry, long *len)
{
#ifndef __trivm__
    FILE *g = fopen(trx, "r");
    if (!g || fseek(g, 0, SEEK_END) < 0) { if (g) fclose(g); return -1; }
    *len = ftell(g);
    fclose(g);
    *entry = symbol("mod_init");
    return *entry ? 0 : -1;
#endif
    /* TRX: word 1 is the entry, word 3 the image in words */
    long words;
    FILE *f = fopen(trx, "r");
    char h[24];
    long w[8];
    if (!f) return -1;
    int ok = fread(h, 1, 24, f) == 24;
    fclose(f);
    if (!ok) return -1;
    for (int i = 0; i < 8; i++) w[i] = h[3 * i] + h[3 * i + 1] * 19683L + h[3 * i + 2] * 19683L * 19683L;
    if (w[0] != 4782969L) return -1;
    *entry = w[1];
    words = w[3];
    *len = words * 3;
    return 0;
}

static long symbol(char *want)
{
    FILE *f = fopen(map, "r");
    char line[256], n[128];
    long a, v = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *e;
        a = strtol(p, &e, 10);
        if (e == p) continue;
        while (*e == ' ') e++;
        int k = 0;
        while (*e && *e != ' ' && *e != '\n' && k < 127) n[k++] = *e++;
        n[k] = 0;
        if (!strcmp(n, want)) { v = a; break; }
    }
    fclose(f);
    return v;
}

/* does KMAP describe the running kernel? its first line ends with
 * "bss ..END", the kernel's own end; a kernel without image_end passes */
static int same_kernel(const char *kmap)
{
    char line[256], v[64];
    long mine = -1, theirs = -1;
    FILE *f = fopen("/proc/sys/kernel/image_end", "r");
    if (f) { if (fgets(v, sizeof v, f)) mine = atol(v); fclose(f); }
    f = fopen(kmap, "r");
    if (f) {
        if (fgets(line, sizeof line, f)) {
            char *p = strstr(line, "bss ..");
            if (p) theirs = atol(p + 6);
        }
        fclose(f);
    }
    if (mine < 0 || theirs < 0 || mine == theirs) return 1;
    fprintf(stderr, "insmod: %s is another kernel's map (its image ends at %ld, the running kernel's at %ld)\n",
            kmap, theirs, mine);
    return 0;
}

int main(int argc, char **argv)
{
    long entry, len, base;
    if (argc != 2) { fprintf(stderr, "usage: insmod MODULE\n"); return 2; }
    if (strchr(argv[1], '/')) snprintf(obj, sizeof obj, "%s", argv[1]);
    else snprintf(obj, sizeof obj, "/lib/modules/%s.o", argv[1]);
    char *b = strrchr(obj, '/');
    snprintf(name, sizeof name, "%s", b ? b + 1 : obj);
    char *dot = strrchr(name, '.');
    if (dot) *dot = 0;
    snprintf(trx, sizeof trx, "/tmp/insmod.%d.trx", (int)getpid());
    snprintf(map, sizeof map, "/tmp/insmod.%d.map", (int)getpid());
    if (access(obj, R_OK) < 0) { perror(obj); return 1; }
    int slot = '-';
    FILE *bs = fopen("/proc/sys/kernel/bootslot", "r");   /* the running kernel's own map */
    if (bs) {
        slot = fgetc(bs);
        fclose(bs);
        char m[64];
        snprintf(m, sizeof m, "/boot/kernel.%c.map", slot);
        if ((slot == 'A' || slot == 'B') && access(m, R_OK) == 0) snprintf(kmap, sizeof kmap, "%s", m);
    }
    /* a VisionFive 2 runs the Image on its boot partition, whatever the
     * slot: its map is the root's; same_kernel catches a mismatch */
    if (access("/usr/lib/visionfive2.map", R_OK) == 0) snprintf(kmap, sizeof kmap, "/usr/lib/visionfive2.map");
    if (!same_kernel(kmap)) {
        if (!strcmp(kmap, "/usr/lib/visionfive2.map"))
            fprintf(stderr, "insmod: boot the VisionFive 2 Image that matches the root (sysupdate installs both)\n");
        return 1;
    }
    if (link_at(FIRST_BASE) < 0 || header(&entry, &len) < 0) {
        fprintf(stderr, "insmod: cannot link %s against %s\n", obj, kmap);
        return 1;
    }
    base = modalloc(len);
    if (base < 0) { perror("insmod: modalloc"); return 1; }
    if (link_at(base) < 0 || header(&entry, &len) < 0) {
        fprintf(stderr, "insmod: cannot link %s at %ld\n", obj, base);
        return 1;
    }
    char *img = malloc(len);
    FILE *f = fopen(trx, "r");
    if (!img || !f || fseek(f, HEADER, SEEK_SET) < 0 || (long)fread(img, 1, len, f) != len) {
        fprintf(stderr, "insmod: cannot read %s\n", trx);
        return 1;
    }
    fclose(f);
    struct modreq r;
    r.base = base;
    r.image = (long)img;
    r.len = len;
    r.name = (long)name;
    r.init = entry;
    r.fini = symbol("mod_exit");
    unlink(trx);
    unlink(map);
    if (modload(&r) < 0) { perror("insmod"); return 1; }
    return 0;
}
