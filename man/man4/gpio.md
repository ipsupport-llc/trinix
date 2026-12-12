# GPIO(4)

## NAME

gpio - the pins of a board's header

## SYNOPSIS

    #include <sys/gpio.h>

    /dev/gpio        (major 15; the VisionFive 2 only)

## DESCRIPTION

`/dev/gpio` drives the general-purpose pins of the VisionFive 2's
40-pin header: the JH7110's SYS GPIO block, as StarFive's 40-Pin GPIO
Header User Guide (v1.3) maps it. Only those 26 pins are there: every
other GPIO drives a part of the board (the SD card, Ethernet, HDMI,
PCIe), and GPIO5 and GPIO6, header pins 8 and 10, carry the serial
console. Root outside a jail only; the node is there only on a board
that has the header.

A pin is named by its GPIO number; `struct gpio_pin` carries it, its
header pin, its setting and the level at the pad:

    struct gpio_pin { long gpio, header, flags, value; };

`flags`: `GPIO_INPUT`, `GPIO_OUTPUT`, `GPIO_PULLUP`, `GPIO_PULLDOWN`,
and `GPIO_OTHER` for a pin a peripheral holds (I2C, SPI, PWM: the
pad's function or its output routes a peripheral's signal).

- `GPIO_GETPIN`: fill in the pin named by `gpio`; EINVAL when it is not
  a header pin.
- `GPIO_NEXT`: the header pin after `gpio`, in header order (`gpio` -1
  for the first); EINVAL after the last.
- `GPIO_CONFIG`: `flags` GPIO_INPUT or GPIO_OUTPUT, with GPIO_PULLUP,
  GPIO_PULLDOWN or neither. An input turns the pad's input and its
  Schmitt trigger on and stops driving it; an output drives the level
  it had (low the first time), its pulls off. Either takes a pin back
  from a peripheral.
- `GPIO_SET`: drive `value`, 0 or 1; the pin becomes an output.

An output keeps its pad's input on, so `value` is the level the pin
really has: a pin driven high and read low is shorted to ground.

The pads run at 3.3 V. Nothing guards against a short: a pin driven
high into ground, or two outputs on one wire, may damage the SoC.

## SEE ALSO

gpioctl(8), docs/BOARDS.md "The 40-pin header"
