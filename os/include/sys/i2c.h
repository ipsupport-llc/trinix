/* sys/i2c.h - /dev/i2c0, /dev/i2c5 (i2c(4)): I2C masters. Shared by the
 * kernel and userland (i2c(8)).
 *
 * One ioctl, one transaction: wlen bytes written to addr, then, after a
 * repeated start, rlen bytes read from it (either part may be 0, not
 * both); a STOP ends it. That covers a register read (write its number,
 * read), a write (the register, then the data) and a probe (read 1). */
#ifndef _SYS_I2C_H
#define _SYS_I2C_H

struct i2c_xfer {
    long addr;                  /* the 7-bit address */
    long wlen, wbuf;            /* bytes written first (wbuf: their address), 256 at most */
    long rlen, rbuf;            /* then bytes read, 256 at most */
};

#define I2C_XFER 0x6901         /* struct i2c_xfer: ENXIO when nothing acknowledges the
                                 * address, EIO for a NACK after it, ETIMEDOUT for a stuck bus */
#define I2C_MAX  256

#endif
