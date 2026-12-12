/* i2c - talk to the devices on an I2C bus (i2c(8), i2c(4)).
 *
 *   i2c [-b BUS] -s                          which addresses answer (0x08-0x77)
 *   i2c [-b BUS] -a ADDR [-r REG] [-c N]     read N bytes (1), from register REG
 *   i2c [-b BUS] -a ADDR -w [-r REG] BYTE... write the bytes, after REG's number
 *
 * BUS is 0 (the header's, the default) or 5 (the board's own, read
 * only); numbers may be decimal or 0x hex. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/i2c.h>

static void usage(void)
{
    fprintf(stderr, "usage: i2c [-b BUS] -s\n"
                    "       i2c [-b BUS] -a ADDR [-r REG] [-c COUNT]\n"
                    "       i2c [-b BUS] -a ADDR -w [-r REG] BYTE...\n");
    exit(2);
}

static long num(const char *s, long max)
{
    char *e;
    long v = strtol(s, &e, 0);
    if (e == s || *e || v < 0 || v > max) usage();
    return v;
}

static int xfer(int fd, long addr, unsigned char *w, long wn, unsigned char *r, long rn)
{
    struct i2c_xfer x;
    x.addr = addr;
    x.wlen = wn;
    x.wbuf = (long)w;
    x.rlen = rn;
    x.rbuf = (long)r;
    return ioctl(fd, I2C_XFER, &x);
}

int main(int argc, char **argv)
{
    long bus = 0, addr = -1, reg = -1, count = 1;
    int scan = 0, write = 0, i;
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        char *o = argv[i];
        if (!strcmp(o, "-s")) scan = 1;
        else if (!strcmp(o, "-w")) write = 1;
        else if (i + 1 < argc && !strcmp(o, "-b")) bus = num(argv[++i], 9);
        else if (i + 1 < argc && !strcmp(o, "-a")) addr = num(argv[++i], 127);
        else if (i + 1 < argc && !strcmp(o, "-r")) reg = num(argv[++i], 255);
        else if (i + 1 < argc && !strcmp(o, "-c")) count = num(argv[++i], I2C_MAX);
        else usage();
    }
    if (scan == (addr >= 0) || (write && i == argc) || (!write && i != argc) || (scan && write) || count < 1) usage();
    char dev[16];
    snprintf(dev, sizeof dev, "/dev/i2c%ld", bus);
    int fd = open(dev, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "i2c: %s: %s\n", dev, strerror(errno));
        return 1;
    }
    unsigned char w[I2C_MAX + 1], r[I2C_MAX];
    if (scan) {                                    /* i2cdetect's grid: a 1-byte read at each */
        int found = 0;
        printf("     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f\n");
        for (int row = 0; row < 8; row++) {
            printf("%02x:", row * 16);
            for (int c = 0; c < 16; c++) {
                int a = row * 16 + c;
                if (a < 8 || a > 0x77) { printf("   "); continue; }
                if (xfer(fd, a, 0, 0, r, 1) == 0) { printf(" %02x", a); found++; }
                else if (errno == ENXIO) printf(" --");
                else printf(" !!");                /* a stuck bus or an error other than no answer */
            }
            printf("\n");
        }
        return found ? 0 : 1;
    }
    long wn = 0;
    if (reg >= 0) w[wn++] = (unsigned char)reg;
    if (write) {
        for (; i < argc; i++) {
            if (wn >= I2C_MAX) usage();
            w[wn++] = (unsigned char)num(argv[i], 255);
        }
        if (xfer(fd, addr, w, wn, 0, 0) < 0) {
            fprintf(stderr, "i2c: 0x%02lx: %s\n", addr, strerror(errno));
            return 1;
        }
        return 0;
    }
    if (xfer(fd, addr, w, wn, r, count) < 0) {
        fprintf(stderr, "i2c: 0x%02lx: %s\n", addr, strerror(errno));
        return 1;
    }
    for (long k = 0; k < count; k++) printf("%02x%s", r[k], k % 16 == 15 || k == count - 1 ? "\n" : " ");
    return 0;
}
