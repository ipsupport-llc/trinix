/* sys/spi.h - /dev/spi0 (spi(4)): an SPI master. Shared by the kernel
 * and userland (spi(8)). Root outside a jail only. */
#ifndef _SYS_SPI_H
#define _SYS_SPI_H

/* one transfer, full duplex: len bytes out of txbuf while len come into
 * rxbuf (either may be 0: zeros go out, what comes in is dropped), with
 * the chip select low for the whole of it */
struct spi_xfer {
    long mode;                  /* 0..3: CPOL << 1 | CPHA */
    long speed_hz;              /* at most; the clock divides down to it */
    long len;                   /* 4096 at most */
    long txbuf, rxbuf;
};

#define SPI_XFER 0x7301
#define SPI_MAX  4096

#endif
