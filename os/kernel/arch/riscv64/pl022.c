/* pl022.c - an ARM PrimeCell PL022 SPI master (the JH7110's SPI0..6), as
 * its technical reference manual (DDI 0194) describes it: Motorola SPI
 * frames of 8 bits, master, polled. The bit clock is the input clock /
 * (CPSDVSR * (1 + SCR)), CPSDVSR even from 2 to 254, SCR 0 to 255: the
 * fastest not above what was asked. The FIFOs hold 8: a byte goes out
 * only while fewer than 8 are on their way, so the receive side never
 * overflows. Plain C over register accessors: tests/rv64/periph runs it. */
#include "pl022.h"

#define CR0 0x00                        /* SCR 15-8, SPH 7, SPO 6, FRF 5-4, DSS 3-0 */
#define CR1 0x04                        /* SSE 1 */
#define DR 0x08
#define SR 0x0c                         /* TNF 1, RNE 2, BSY 4 */
#define CPSR 0x10
#define SSE 2U
#define TNF 2U
#define RNE 4U
#define FIFO 8

/* the divisors for no more than hz: CPSDVSR (even) and SCR, the fastest */
static void divisors(unsigned long rate, long hz, unsigned int *cps, unsigned int *scr)
{
    unsigned long best = 0;
    *cps = 254;
    *scr = 255;
    for (unsigned int c = 2; c <= 254; c += 2) {
        unsigned long s = (rate + (unsigned long)hz * c - 1) / ((unsigned long)hz * c);   /* 1 + SCR */
        if (s < 1) s = 1;
        if (s > 256) continue;
        unsigned long got = rate / (c * s);
        if (got <= (unsigned long)hz && got > best) { best = got; *cps = c; *scr = (unsigned int)(s - 1); }
    }
}

long pl022_hz(unsigned long rate, long hz)
{
    unsigned int c, s;
    if (hz <= 0) return 0;
    divisors(rate, hz, &c, &s);
    return (long)(rate / (c * (s + 1)));
}

int pl022_xfer(struct pl022 *p, unsigned long rate, int mode, long hz,
               const unsigned char *tx, unsigned char *rx, int len)
{
    unsigned int cps, scr;
    if (mode < 0 || mode > 3 || hz <= 0 || len < 0) return -1;
    divisors(rate, hz, &cps, &scr);
    p->write(CR1, 0);
    p->write(CPSR, cps);
    p->write(CR0, scr << 8 | (unsigned int)(mode & 1) << 7 | (unsigned int)(mode >> 1) << 6 | 7U);
    while (p->read(SR) & RNE) (void)p->read(DR);
    p->write(CR1, SSE);
    long until = p->us() + 100000 + (long)len * 8 * 1000000L / pl022_hz(rate, hz) * 2;
    int sent = 0, got = 0;
    while (got < len) {
        if (sent < len && sent - got < FIFO && (p->read(SR) & TNF)) {
            p->write(DR, tx ? tx[sent] : 0);
            sent++;
            continue;
        }
        if (p->read(SR) & RNE) {
            unsigned int v = p->read(DR) & 0xffU;
            if (rx) rx[got] = (unsigned char)v;
            got++;
            continue;
        }
        if (p->us() > until) { p->write(CR1, 0); return -3; }
    }
    p->write(CR1, 0);
    return 0;
}
