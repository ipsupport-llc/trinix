# GPIOCTL(8)

## NAME

gpioctl - read and drive the board's header pins

## SYNOPSIS

    gpioctl -l
    gpioctl PIN [0 | 1]
    gpioctl -c PIN in | out [pu | pd | pn]

## DESCRIPTION

**gpioctl** works the VisionFive 2's 40-pin header through gpio(4).
PIN is a GPIO number (`44` or `GPIO44`) or a header pin (`p40`).

- **-l**: every header pin, in header order: the pin, its GPIO, input,
  output or other (a peripheral's), its pull, and the level at it.
- **PIN**: the level at the pin, 0 or 1.
- **PIN 0** or **PIN 1**: drive it low or high; it becomes an output.
- **-c PIN in|out**: make it an input or an output, with a pull-up
  (`pu`), a pull-down (`pd`) or none (`pn`, the default).

## EXIT STATUS

0, 1 when the device or the pin is not there, 2 for a wrong command
line.

## EXAMPLES

An LED from header pin 40 (GPIO44) through a resistor to ground:

    gpioctl p40 1
    gpioctl p40 0

A button from pin 37 (GPIO60) to ground:

    gpioctl -c GPIO60 in pu
    gpioctl GPIO60          # 1 released, 0 pressed

## SEE ALSO

gpio(4)
