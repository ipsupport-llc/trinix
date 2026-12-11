/* chvt - show screen terminal N (chvt(8)): 1 is /dev/ttyv0, as Alt+F1.
 * Root only, like the font (vtfont(8)). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define VT_ACTIVATE 0x5606

int main(int argc, char **argv)
{
    if (argc != 2 || atoi(argv[1]) < 1) {
        fprintf(stderr, "usage: chvt N   (1 for ttyv0)\n");
        return 2;
    }
    int fd = open("/dev/ttyv0", O_RDWR | O_NOCTTY);
    if (fd < 0) {
        fprintf(stderr, "chvt: %s\n", errno == ENXIO ? "no screen" : strerror(errno));
        return 1;
    }
    if (ioctl(fd, VT_ACTIVATE, (long)atoi(argv[1])) < 0) {
        fprintf(stderr, "chvt: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
