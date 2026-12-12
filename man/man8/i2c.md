# I2C(8)

## NAME

i2c - talk to the devices on an I2C bus

## SYNOPSIS

    i2c [-b bus] -s
    i2c [-b bus] -a addr [-r reg] [-c count]
    i2c [-b bus] -a addr -w [-r reg] byte ...

## DESCRIPTION

**i2c** works an I2C bus through i2c(4). *bus* is 0, the 40-pin
header's (the default), or 5, the board's own (read only). Numbers are
decimal or `0x` hexadecimal.

- **-s**: probe every address from 0x08 to 0x77 with a 1-byte read and
  print a grid of those that answer, as i2cdetect does (`--` no
  answer, `!!` another error). Exit status 0 when one answered.
- **-a** *addr*: the device. Alone, read *count* bytes (1) from it;
  with **-r** *reg*, from that register (its number written first,
  then a repeated start). The bytes print in hexadecimal, 16 a line.
- **-w**: write the *byte*s, after *reg*'s number when **-r** is given.

## EXIT STATUS

0; 1 when the device does not answer or the bus fails; 2 for a wrong
command line.

## EXAMPLES

What is on the header's bus, and on the board's:

    i2c -s
    i2c -b 5 -s

The first 64 bytes of the board's EEPROM (StarFive's "SFVF" record:
the board's serial number and MAC addresses):

    i2c -b 5 -a 0x50 -r 0 -c 64

A BME280 sensor at 0x76 on the header: its chip ID (0x60), then a
measurement started:

    i2c -a 0x76 -r 0xd0
    i2c -a 0x76 -w -r 0xf4 0x27

## SEE ALSO

i2c(4), gpioctl(8)
