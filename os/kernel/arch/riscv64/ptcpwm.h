/* ptcpwm.h - the OpenCores PTC timers the JH7110 drives PWM with (ptcpwm.c). */
#ifndef PTCPWM_H
#define PTCPWM_H

struct ptcpwm {
    unsigned int (*read)(long off);
    void (*write)(long off, unsigned int value);
};

/* channel ch: period and high time in ns from a clock of rate Hz; off
 * when !on. 0, or -1 for a period below 2 counts or above 32 bits. */
int ptcpwm_set(struct ptcpwm *p, int ch, unsigned long rate, long period_ns, long duty_ns, int on);
void ptcpwm_get(struct ptcpwm *p, int ch, unsigned long rate, long *period_ns, long *duty_ns, int *on);

#endif
