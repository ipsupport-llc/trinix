/* spi - one transfer on the board's SPI bus (spi(8), spi(4)).
 *
 *   spi [-m MODE] [-s HZ] [-c COUNT] [BYTE...]
 *
 * The BYTEs (decimal or 0x hex) go out while as many come in, then
 * COUNT more zeros out to read COUNT more; what came in prints in hex,
 * 16 a line. MODE 0..3 (CPOL << 1 | CPHA, 0); HZ at most (1000000). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/spi.h>

static void usage(void)
{
    fprintf(stderr, "usage: spi [-m MODE] [-s HZ] [-c COUNT] [BYTE...]\n");
    exit(2);
}

static long num(const char *s, long max)
{
    char *e;
    long v = strtol(s, &e, 0);
    if (e == s || *e || v < 0 || v > max) usage();
    return v;
}

int main(int argc, char **argv)
{
    long mode = 0, hz = 1000000, count = 0, n = 0;
    static unsigned char tx[SPI_MAX], rx[SPI_MAX];
    for (int i = 1; i < argc; i++) {               /* options and bytes in any order */
        if (argv[i][0] == '-') {
            if (i + 1 >= argc) usage();
            if (!strcmp(argv[i], "-m")) mode = num(argv[++i], 3);
            else if (!strcmp(argv[i], "-s")) hz = num(argv[++i], 100000000);
            else if (!strcmp(argv[i], "-c")) count = num(argv[++i], SPI_MAX);
            else usage();
        } else {
            if (n >= SPI_MAX) usage();
            tx[n++] = (unsigned char)num(argv[i], 255);
        }
    }
    if (n + count < 1 || n + count > SPI_MAX || hz < 1) usage();
    int fd = open("/dev/spi0", O_RDWR);
    if (fd < 0) { fprintf(stderr, "spi: /dev/spi0: %s\n", strerror(errno)); return 1; }
    struct spi_xfer x;
    x.mode = mode;
    x.speed_hz = hz;
    x.len = n + count;
    x.txbuf = (long)tx;
    x.rxbuf = (long)rx;
    if (ioctl(fd, SPI_XFER, &x) < 0) { fprintf(stderr, "spi: %s\n", strerror(errno)); return 1; }
    for (long k = 0; k < x.len; k++) printf("%02x%s", rx[k], k % 16 == 15 || k == x.len - 1 ? "\n" : " ");
    return 0;
}
