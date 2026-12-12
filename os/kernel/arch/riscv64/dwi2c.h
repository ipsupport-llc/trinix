/* dwi2c.h - a Synopsys DesignWare I2C master (dwi2c.c). */
#ifndef DWI2C_H
#define DWI2C_H

struct dwi2c {
    unsigned int (*read)(long off);
    void (*write)(long off, unsigned int value);
    long (*us)(void);                   /* a microsecond clock */
    int tar;                            /* the address the controller targets now, -1 none */
};

int dwi2c_init(struct dwi2c *b);        /* master, 100 kHz from up to 50 MHz: 0, -1 */
/* wn bytes of w to addr, then rn bytes into r: 0, -1 no acknowledge of
 * the address, -2 a NACK after it or another abort, -3 timed out */
int dwi2c_xfer(struct dwi2c *b, int addr, const unsigned char *w, int wn, unsigned char *r, int rn);

#endif
