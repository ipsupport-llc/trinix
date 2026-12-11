/* vtfont - load the screen's font (vtfont(8)).
 *
 *   vtfont NAME|FILE    load a font: NAME is /usr/share/vtfont/NAME.vtf.gz
 *                       (or .vtf), FILE a path; a .gz file is read
 *                       through gzip -cd
 *   vtfont -d           back to the kernel's own (ASCII and line drawing)
 *   vtfont -l           the fonts in /usr/share/vtfont
 *
 * A font file (tools/mkfont.py writes them): "VTF1", the glyph count and
 * the height (16) as 4-byte little-endian words, the code points, 4
 * bytes each and ascending, then 16 bytes a glyph, a byte a row with bit
 * 7 the leftmost pixel. The font goes to the kernel with VT_SETFONT on a
 * screen terminal; every terminal shows it at once. Root only. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DIR_FONTS "/usr/share/vtfont"
#define VT_SETFONT 0x5671
struct vt_font { long count, codes, bits; };

static void die(const char *msg)
{
    fprintf(stderr, "vtfont: %s\n", msg);
    exit(1);
}

static int ends_with(const char *s, const char *tail)
{
    size_t n = strlen(s), m = strlen(tail);
    return n >= m && !strcmp(s + n - m, tail);
}

/* the whole file, through gzip -cd for a .gz */
static unsigned char *slurp(const char *path, long *size)
{
    FILE *f;
    char cmd[600];
    int gz = ends_with(path, ".gz");
    if (gz) {
        if (strchr(path, '\'')) die("a file name with a quote");
        snprintf(cmd, sizeof cmd, "gzip -cd '%s'", path);
        f = popen(cmd, "r");
    } else f = fopen(path, "r");
    if (!f) { fprintf(stderr, "vtfont: %s: %s\n", path, strerror(errno)); exit(1); }
    long cap = 65536, n = 0;
    unsigned char *buf = malloc(cap);
    int c;
    while (buf && (c = getc(f)) != EOF) {
        if (n == cap) buf = realloc(buf, cap *= 2);
        if (buf) buf[n++] = (unsigned char)c;
    }
    int bad = gz ? pclose(f) != 0 : fclose(f) != 0;
    if (!buf) die("out of memory");
    if (bad) { fprintf(stderr, "vtfont: %s: cannot read it\n", path); exit(1); }
    *size = n;
    return buf;
}

static unsigned long le32(const unsigned char *p)
{
    return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static int screen(void)
{
    int fd = open("/dev/ttyv0", O_RDWR | O_NOCTTY);
    if (fd < 0) die(errno == ENXIO ? "no screen" : "cannot open /dev/ttyv0");
    return fd;
}

static void load(const char *path)
{
    long size;
    unsigned char *b = slurp(path, &size);
    if (size < 12 || memcmp(b, "VTF1", 4)) die("not a font file (VTF1)");
    long count = (long)le32(b + 4), height = (long)le32(b + 8);
    if (height != 16) die("only 8x16 fonts");
    if (count < 1 || count > 65536 || size != 12 + count * 20) die("a font file of the wrong size");
    unsigned int *codes = malloc(count * sizeof *codes);
    if (!codes) die("out of memory");
    for (long i = 0; i < count; i++) codes[i] = (unsigned int)le32(b + 12 + 4 * i);
    struct vt_font f = { count, (long)codes, (long)(b + 12 + 4 * count) };
    int fd = screen();
    if (ioctl(fd, VT_SETFONT, &f) < 0) {
        fprintf(stderr, "vtfont: %s: %s\n", path, strerror(errno));
        exit(1);
    }
}

static void list(void)
{
    DIR *d = opendir(DIR_FONTS);
    struct dirent *e;
    if (!d) die("no " DIR_FONTS);
    while ((e = readdir(d))) {
        char *dot = strstr(e->d_name, ".vtf");
        if (dot && (!dot[4] || !strcmp(dot + 4, ".gz"))) printf("%.*s\n", (int)(dot - e->d_name), e->d_name);
    }
    closedir(d);
}

int main(int argc, char **argv)
{
    if (argc != 2) die("usage: vtfont NAME|FILE | -d | -l");
    if (!strcmp(argv[1], "-l")) { list(); return 0; }
    if (!strcmp(argv[1], "-d")) {
        struct vt_font f = { 0, 0, 0 };
        if (ioctl(screen(), VT_SETFONT, &f) < 0) { perror("vtfont"); return 1; }
        return 0;
    }
    char path[512];
    const char *p = argv[1];
    if (!strchr(p, '/')) {
        snprintf(path, sizeof path, DIR_FONTS "/%s.vtf.gz", p);
        if (access(path, R_OK) != 0) snprintf(path, sizeof path, DIR_FONTS "/%s.vtf", p);
        p = path;
    }
    load(p);
    return 0;
}
