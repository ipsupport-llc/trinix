# SPI(4)

## NAME

spi - the board's SPI master

## SYNOPSIS

    #include <sys/spi.h>

    /dev/spi0        (major 18; the VisionFive 2 only)

## DESCRIPTION

The JH7110's SPI0, an ARM PL022, on the 40-pin header: MOSI pin 19
(GPIO52), MISO pin 21 (GPIO53, pulled up), SCLK pin 23 (GPIO48), CE0
pin 24 (GPIO49). Frames of 8 bits, polled. The bit clock is the APB
clock (49.5 MHz) divided down to no more than asked, from some 24.75
MHz to 760 Hz. CE0 is driven as a GPIO, low for a whole transfer: the
PL022's own frame signal goes high between bytes in mode 0 and 2,
which most devices take as the end of a command. Root outside a jail
only; the node is there only on a board with the controller.

    struct spi_xfer { long mode, speed_hz, len, txbuf, rxbuf; };

`SPI_XFER` sends `len` bytes (4096 at most) from `txbuf` while `len`
come into `rxbuf`, full duplex, in SPI mode `mode` (0 to 3: CPOL << 1
| CPHA) at no more than `speed_hz`. A null `txbuf` sends zeros, a null
`rxbuf` drops what comes in. ETIMEDOUT when the controller does not
finish, EINVAL for a bad mode, speed or length.

## SEE ALSO

spi(8), gpio(4)
