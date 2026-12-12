/* pwm - the board's PWM outputs (pwm(8), pwm(4)).
 *
 *   pwm                        every channel: on or off, period, high time
 *   pwm CH PERIOD HIGH         run channel CH: a cycle of PERIOD, high for HIGH
 *   pwm CH off                 stop it (the pin stays low)
 *
 * Times take s, ms, us or ns (ns without one); HIGH may be a percentage
 * of the period (25%). Channel 0 is header pin 32, channel 1 pin 33. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/pwm.h>

static void usage(void)
{
    fprintf(stderr, "usage: pwm [CHANNEL PERIOD HIGH | CHANNEL off]\n"
                    "       times: 20ms, 500us, 1s, 1500 (ns); HIGH may be 25%%\n");
    exit(2);
}

/* a time in ns; per > 0: a percentage of it allowed */
static long ns_of(const char *s, long per)
{
    char *e;
    long v = strtol(s, &e, 10);
    if (e == s || v < 0) usage();
    if (!strcmp(e, "%") && per > 0) return v > 100 ? (usage(), 0) : per / 100 * v + per % 100 * v / 100;
    if (!*e || !strcmp(e, "ns")) return v;
    if (!strcmp(e, "us")) return v * 1000;
    if (!strcmp(e, "ms")) return v * 1000000;
    if (!strcmp(e, "s")) return v * 1000000000;
    usage();
    return 0;
}

static void show(struct pwm_state *s)
{
    if (!s->enabled) { printf("pwm%ld  off\n", s->channel); return; }
    long mhz = s->period_ns ? 1000000000000L / s->period_ns : 0;   /* millihertz: a slow one is not 0 Hz */
    printf("pwm%ld  on  period %ld ns (%ld.%03ld Hz)  high %ld ns (%ld%%)\n", s->channel, s->period_ns,
           mhz / 1000, mhz % 1000, s->duty_ns, s->period_ns ? s->duty_ns * 100 / s->period_ns : 0);
}

int main(int argc, char **argv)
{
    if (argc != 1 && argc != 3 && argc != 4) usage();
    int fd = open("/dev/pwm", O_RDWR);
    if (fd < 0) { fprintf(stderr, "pwm: /dev/pwm: %s\n", strerror(errno)); return 1; }
    struct pwm_state s;
    if (argc == 1) {
        for (s.channel = 0; s.channel < PWM_CHANNELS; s.channel++) {
            long ch = s.channel;
            if (ioctl(fd, PWM_GET, &s) < 0) { fprintf(stderr, "pwm: %s\n", strerror(errno)); return 1; }
            s.channel = ch;
            show(&s);
        }
        return 0;
    }
    char *e;
    s.channel = strtol(argv[1], &e, 10);
    if (*e || s.channel < 0 || s.channel >= PWM_CHANNELS) usage();
    if (argc == 3) {
        if (strcmp(argv[2], "off")) usage();
        if (ioctl(fd, PWM_GET, &s) < 0) { fprintf(stderr, "pwm: %s\n", strerror(errno)); return 1; }
        s.enabled = 0;
        if (!s.period_ns) s.period_ns = 1000;
    } else {
        s.period_ns = ns_of(argv[2], 0);
        s.duty_ns = ns_of(argv[3], s.period_ns);
        s.enabled = 1;
    }
    if (ioctl(fd, PWM_SET, &s) < 0) {
        fprintf(stderr, "pwm: %s\n", errno == EINVAL ? "a period the clock cannot make (from some 40 ns to 80 s), or HIGH above it" : strerror(errno));
        return 1;
    }
    show(&s);
    return 0;
}
