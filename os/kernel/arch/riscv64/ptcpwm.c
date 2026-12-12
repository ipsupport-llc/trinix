/* ptcpwm.c - PWM on the JH7110's OpenCores PTC timers, as StarFive's
 * pwm-starfive-ptc.c drives them: channel N's registers at 0x10 * N
 * (N < 4): CNTR (the count), HRC (the count where the output goes
 * high), LRC (where it goes low and the count starts again), CTRL (bit
 * 0 EN, 3 OE). So a cycle is LRC counts and the high time LRC - HRC.
 * Plain C over register accessors: tests/rv64/periph runs it on a model. */
#include "ptcpwm.h"

#define CNTR 0x0
#define HRC 0x4
#define LRC 0x8
#define CTRL 0xc
#define EN 1U
#define OE 8U

/* ns at rate Hz, rounded to the nearest count */
static long counts(unsigned long rate, long ns)
{
    return (long)(((unsigned long)ns * rate + 500000000UL) / 1000000000UL);
}

int ptcpwm_set(struct ptcpwm *p, int ch, unsigned long rate, long period_ns, long duty_ns, int on)
{
    long base = 0x10L * ch;
    if (ch < 0 || ch > 3 || period_ns <= 0 || duty_ns < 0 || duty_ns > period_ns) return -1;
    if (!on) {
        p->write(base + CTRL, p->read(base + CTRL) & ~(EN | OE));
        return 0;
    }
    long lrc = counts(rate, period_ns), high = counts(rate, duty_ns);
    if (lrc < 2 || lrc > 0xffffffffL) return -1;
    if (high > lrc) high = lrc;
    p->write(base + CTRL, p->read(base + CTRL) & ~EN);
    p->write(base + HRC, (unsigned int)(lrc - high));
    p->write(base + LRC, (unsigned int)lrc);
    p->write(base + CNTR, 0);
    p->write(base + CTRL, p->read(base + CTRL) | EN | OE);
    return 0;
}

void ptcpwm_get(struct ptcpwm *p, int ch, unsigned long rate, long *period_ns, long *duty_ns, int *on)
{
    long base = 0x10L * ch;
    unsigned long lrc = p->read(base + LRC), hrc = p->read(base + HRC);
    *on = (p->read(base + CTRL) & EN) != 0;
    *period_ns = rate ? (long)(lrc * 1000000000UL / rate) : 0;
    *duty_ns = rate && lrc >= hrc ? (long)((lrc - hrc) * 1000000000UL / rate) : 0;
}
