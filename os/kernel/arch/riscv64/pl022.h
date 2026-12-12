/* pl022.h - an ARM PrimeCell PL022 SPI master (pl022.c). */
#ifndef PL022_H
#define PL022_H

struct pl022 {
    unsigned int (*read)(long off);
    void (*write)(long off, unsigned int value);
    long (*us)(void);
};

/* mode 0..3 at no more than hz from a clock of rate Hz: len bytes of tx
 * (0: zeros) out while len come into rx (0: dropped). 0, -1 a bad
 * argument, -3 timed out. The chip select is the caller's. */
int pl022_xfer(struct pl022 *s, unsigned long rate, int mode, long hz,
               const unsigned char *tx, unsigned char *rx, int len);
long pl022_hz(unsigned long rate, long hz);    /* the clock it runs at for hz */

#endif
