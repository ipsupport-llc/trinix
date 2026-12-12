# SPI(8)

## NAME

spi - one transfer on the board's SPI bus

## SYNOPSIS

    spi [-m mode] [-s hz] [-c count] [byte ...]

## DESCRIPTION

**spi** makes one transfer through spi(4), with CE0 (header pin 24)
low for the whole of it: the *byte*s (decimal or `0x` hexadecimal) go
out while as many come in, then *count* more zeros go out to read
*count* more. What came in prints in hexadecimal, 16 a line. **-m**
is the SPI mode, 0 to 3 (0); **-s** the most hertz (1000000). Options
and bytes may come in any order.

## EXAMPLES

A SPI flash's JEDEC ID (command 0x9f, three bytes back; the first
byte read is what came in while the command went out):

    spi 0x9f -c 3

With MOSI (pin 19) wired to MISO (pin 21), what goes out comes back:

    spi 1 2 3 4

## SEE ALSO

spi(4), gpioctl(8)
