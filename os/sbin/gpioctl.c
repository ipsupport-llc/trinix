/* gpioctl - the pins of the board's header (gpioctl(8), gpio(4)).
 *
 *   gpioctl -l                     every header pin: its GPIO, setting, level
 *   gpioctl PIN                    the level at the pin (0 or 1)
 *   gpioctl PIN 0|1                drive it (it becomes an output)
 *   gpioctl -c PIN in|out [pu|pd|pn]   an input or an output, pulled up, down or not
 *
 * PIN is a GPIO number (44 or GPIO44) or a header pin (p40). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/gpio.h>

static int fd;

static void usage(void)
{
    fprintf(stderr, "usage: gpioctl -l | PIN [0|1] | -c PIN in|out [pu|pd|pn]\n"
                    "       PIN: a GPIO number (44, GPIO44) or a header pin (p40)\n");
    exit(2);
}

/* the GPIO a name means, -1 when no header pin has it */
static long pin_of(char *s)
{
    struct gpio_pin p;
    char *e;
    if ((s[0] == 'p' || s[0] == 'P') && s[1] >= '0' && s[1] <= '9') {
        long want = strtol(s + 1, &e, 10);
        if (*e) return -1;
        for (p.gpio = -1; ioctl(fd, GPIO_NEXT, &p) == 0; )
            if (p.header == want) return p.gpio;
        return -1;
    }
    if (!strncasecmp(s, "gpio", 4)) s += 4;
    long g = strtol(s, &e, 10);
    if (e == s || *e) return -1;
    p.gpio = g;
    return ioctl(fd, GPIO_GETPIN, &p) == 0 ? g : -1;
}

static void show(struct gpio_pin *p)
{
    const char *what = p->flags & GPIO_OTHER ? "other" : p->flags & GPIO_OUTPUT ? "output" :
                       p->flags & GPIO_INPUT ? "input" : "off";
    const char *pull = p->flags & GPIO_PULLUP ? "pull-up" : p->flags & GPIO_PULLDOWN ? "pull-down" : "";
    printf("pin %2ld  GPIO%-3ld %-7s %-9s %ld\n", p->header, p->gpio, what, pull, p->value);
}

int main(int argc, char **argv)
{
    if (argc < 2) usage();
    fd = open("/dev/gpio", O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "gpioctl: /dev/gpio: %s\n", strerror(errno));
        return 1;
    }
    struct gpio_pin p;
    if (!strcmp(argv[1], "-l")) {
        if (argc != 2) usage();
        for (p.gpio = -1; ioctl(fd, GPIO_NEXT, &p) == 0; ) show(&p);
        return 0;
    }
    if (!strcmp(argv[1], "-c")) {
        if (argc < 4 || argc > 5) usage();
        long g = pin_of(argv[2]);
        if (g < 0) { fprintf(stderr, "gpioctl: %s: not a header pin\n", argv[2]); return 1; }
        long flags = !strcmp(argv[3], "in") ? GPIO_INPUT : !strcmp(argv[3], "out") ? GPIO_OUTPUT : 0;
        if (!flags) usage();
        if (argc == 5) {
            if (!strcmp(argv[4], "pu")) flags |= GPIO_PULLUP;
            else if (!strcmp(argv[4], "pd")) flags |= GPIO_PULLDOWN;
            else if (strcmp(argv[4], "pn")) usage();
        }
        p.gpio = g;
        p.flags = flags;
        if (ioctl(fd, GPIO_CONFIG, &p) < 0) { fprintf(stderr, "gpioctl: GPIO%ld: %s\n", g, strerror(errno)); return 1; }
        return 0;
    }
    if (argc > 3) usage();
    long g = pin_of(argv[1]);
    if (g < 0) { fprintf(stderr, "gpioctl: %s: not a header pin\n", argv[1]); return 1; }
    p.gpio = g;
    if (argc == 3) {
        if (strcmp(argv[2], "0") && strcmp(argv[2], "1")) usage();
        p.value = argv[2][0] - '0';
        if (ioctl(fd, GPIO_SET, &p) < 0) { fprintf(stderr, "gpioctl: GPIO%ld: %s\n", g, strerror(errno)); return 1; }
        return 0;
    }
    if (ioctl(fd, GPIO_GETPIN, &p) < 0) { fprintf(stderr, "gpioctl: GPIO%ld: %s\n", g, strerror(errno)); return 1; }
    printf("%ld\n", p.value);
    return 0;
}
