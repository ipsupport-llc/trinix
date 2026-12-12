# I2C(4)

## NAME

i2c - I2C buses

## SYNOPSIS

    #include <sys/i2c.h>

    /dev/i2c0        (major 16, minor 0; the VisionFive 2's header, pins 3 and 5)
    /dev/i2c5        (minor 5; the board's own: PMIC, EEPROM; read only)

## DESCRIPTION

The JH7110's DesignWare I2C masters, at 100 kHz, polled. /dev/i2c0 is
I2C0 on the 40-pin header: SDA on pin 3 (GPIO58), SCL on pin 5
(GPIO57), which it takes from gpio(4) when it first opens (the pins
then show as `other`), with the board's pull-ups. /dev/i2c5 is the bus
of the board's power controller (AXP15060 at 0x36) and its EEPROM
(0x50): only reads go through, at most a register's number written
before one, as a write there could change the CPU's voltage. The nodes
are there only on a board that has the buses (the device tree says
where they are, their clocks, resets and pins). Root outside a jail
only.

One ioctl, one transaction:

    struct i2c_xfer { long addr, wlen, wbuf, rlen, rbuf; };

`I2C_XFER` writes `wlen` bytes from `wbuf` to the 7-bit address
`addr`, then, after a repeated start, reads `rlen` bytes into `rbuf`;
either may be 0, not both, 256 at most; a STOP ends it. A register
read is the register's number written and the bytes read; a write is
the register's number and the data; a probe is a 1-byte read.

## ERRORS

- ENXIO: nothing acknowledged the address.
- EIO: a byte after the address was not acknowledged, or another abort.
- ETIMEDOUT: the bus did not finish in time (held low by a device).
- EPERM: a write on /dev/i2c5.
- EINVAL: an address above 127, a length above 256, both lengths 0.

## SEE ALSO

i2c(8), gpio(4), docs/BOARDS.md "The 40-pin header"
