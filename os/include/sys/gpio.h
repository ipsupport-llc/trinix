/* sys/gpio.h - /dev/gpio (gpio(4)): the pins of a board's pin header.
 * Shared by the kernel and userland (gpioctl(8)).
 *
 * A pin is named by its GPIO number; only the header's pins are there
 * (the others drive the board's own parts), and not those of the serial
 * console. Root outside a jail only. */
#ifndef _SYS_GPIO_H
#define _SYS_GPIO_H

struct gpio_pin {
    long gpio;                  /* the GPIO number */
    long header;                /* its pin on the header (1..40) */
    long flags;                 /* GPIO_* below */
    long value;                 /* the level at the pad: 0 or 1 */
};

#define GPIO_INPUT    1         /* reads the pad */
#define GPIO_OUTPUT   2         /* drives the pad */
#define GPIO_PULLUP   4
#define GPIO_PULLDOWN 8
#define GPIO_OTHER    16        /* given to a peripheral (I2C, SPI, PWM ...), not a plain GPIO */

#define GPIO_GETPIN   0x4701    /* struct gpio_pin: fill in for .gpio; EINVAL when not a header pin */
#define GPIO_CONFIG   0x4702    /* struct gpio_pin: .flags, INPUT or OUTPUT with PULLUP, PULLDOWN or neither */
#define GPIO_SET      0x4703    /* struct gpio_pin: drive .value (the pin becomes an output) */
#define GPIO_NEXT     0x4704    /* struct gpio_pin: the header pin after .gpio (-1 for the first); EINVAL after the last */

#endif
