/* jhgpio.h - the JH7110's SYS GPIO block for the pin header (jhgpio.c). */
#ifndef JHGPIO_H
#define JHGPIO_H

struct jhgpio {
    unsigned int (*read)(long off);
    void (*write)(long off, unsigned int value);
};

struct gpio_pin;
void jhgpio_start(struct jhgpio *g);           /* the block's input side on, its interrupts masked */
/* a device tree pinmux cell (pin, function, doen, dout, din) applied,
 * the pad's configuration bits pad_set set and pad_clear cleared */
void jhgpio_pinmux(struct jhgpio *g, unsigned int v, unsigned int pad_set, unsigned int pad_clear);
int jhgpio_header(long gpio);                  /* its header pin, 0 when it is not one we offer */
long jhgpio_next(long gpio);                   /* the header GPIO after gpio (-1: the first), -1 after the last */
int jhgpio_get(struct jhgpio *g, struct gpio_pin *p);   /* these: 0, or -1 for no such pin or setting */
int jhgpio_config(struct jhgpio *g, long gpio, long flags);
int jhgpio_set(struct jhgpio *g, long gpio, long value);

#endif
