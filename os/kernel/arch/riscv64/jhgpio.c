/* jhgpio.c - the JH7110's SYS GPIO block for the VisionFive 2's 40-pin
 * header: /dev/gpio (gpio(4), sys/gpio.h). Plain C over two register
 * accessors, so tests/rv64/gpio runs it against a model on the host.
 *
 * The block, four pins a register (a byte each): DOEN at 0x000 (0 the
 * output drives, 1 it does not; other values route a peripheral's
 * enable), DOUT at 0x040 (0 low, 1 high; other values a peripheral's
 * signal), the pads' levels in GPIOIN at 0x118 (a bit each, two words),
 * a pad's configuration at 0x120 + 4 * pin (bit 0 input enable, 3 pull
 * up, 4 pull down, 6 Schmitt trigger), and for the pads that have one a
 * function select of two bits (0: GPIO). Linux's pinctrl-starfive-jh7110
 * drives it the same way: an input enables the pad's input and Schmitt
 * trigger and releases the output; an output drives DOUT, enables
 * DOEN and turns the input, trigger and pulls off.
 *
 * Only the header's pins (StarFive's 40-Pin GPIO Header User Guide,
 * v1.3), less GPIO5 and GPIO6, the serial console's: every other pin
 * drives a part of the board (the SD card, Ethernet, HDMI, PCIe).
 * Unlike Linux an output keeps its pad's input on: a read gives the
 * level the pin really has (a short to ground shows).
 * The calls return 0, or -1 for a pin or setting that is not there. */
#include <sys/gpio.h>
#include "jhgpio.h"

#define DOEN     0x000
#define DOUT     0x040
#define GPIOIN   0x118
#define PADCFG   0x120
#define PAD_IE   1U
#define PAD_PU   (1U << 3)
#define PAD_PD   (1U << 4)
#define PAD_SMT  (1U << 6)

/* by header pin: GPIO, header pin, the function select (offset, shift) */
static const struct { int gpio, pin; int fsel, fshift; } header[] = {
    { 58, 3, 0x2ac, 15 }, { 57, 5, 0x2ac, 12 }, { 55, 7, 0x2ac, 6 },
    { 42, 11, 0x2a8, 3 }, { 38, 12, 0x2a4, 23 }, { 43, 13, 0x2a8, 6 },
    { 47, 15, 0x2a8, 18 }, { 54, 16, 0x2ac, 4 }, { 51, 18, 0x2a8, 30 },
    { 52, 19, 0x2ac, 0 }, { 53, 21, 0x2ac, 2 }, { 50, 22, 0x2a8, 27 },
    { 48, 23, 0x2a8, 21 }, { 49, 24, 0x2a8, 24 }, { 56, 26, 0x2ac, 9 },
    { 45, 27, 0x2a8, 12 }, { 40, 28, 0x2a4, 29 }, { 37, 29, 0x2a4, 20 },
    { 39, 31, 0x2a4, 26 }, { 46, 32, 0x2a8, 15 }, { 59, 33, 0x2ac, 18 },
    { 63, 35, 0x2ac, 30 }, { 36, 36, 0x2a4, 17 }, { 60, 37, 0x2ac, 21 },
    { 61, 38, 0x2ac, 24 }, { 44, 40, 0x2a8, 9 },
};
#define NHEADER ((int)(sizeof header / sizeof header[0]))

#define GPI      0x080                  /* a byte each peripheral input: the pad it reads, + 2 */
#define GPIOEN   0x0dc
#define GPIOIC0  0x0e8
#define GPIOIE0  0x100

/* GPIOIN reads 0 for every pin until GPIOEN is 1 (seen on the board);
 * Linux sets it when it starts the block's interrupts, masked first */
void jhgpio_start(struct jhgpio *g)
{
    g->write(GPIOIE0, 0);
    g->write(GPIOIE0 + 4, 0);
    g->write(GPIOIC0, ~0U);
    g->write(GPIOIC0 + 4, ~0U);
    g->write(GPIOEN, 1);
}

static int slot(long gpio)
{
    for (int i = 0; i < NHEADER; i++) if (header[i].gpio == gpio) return i;
    return -1;
}

int jhgpio_header(long gpio) { int i = slot(gpio); return i < 0 ? 0 : header[i].pin; }

long jhgpio_next(long gpio)
{
    if (gpio < 0) return header[0].gpio;
    int i = slot(gpio);
    return i < 0 || i + 1 >= NHEADER ? -1 : header[i + 1].gpio;
}

static unsigned int byte_of(struct jhgpio *g, long base, long gpio)
{
    return g->read(base + 4 * (gpio / 4)) >> (8 * (gpio % 4)) & 0xffU;
}

static void set_byte(struct jhgpio *g, long base, long gpio, unsigned int v)
{
    long off = base + 4 * (gpio / 4);
    int shift = 8 * (int)(gpio % 4);
    g->write(off, (g->read(off) & ~(0xffU << shift)) | (v & 0xffU) << shift);
}

static void pad(struct jhgpio *g, long gpio, unsigned int clear, unsigned int set)
{
    long off = PADCFG + 4 * gpio;
    g->write(off, (g->read(off) & ~clear) | set);
}

int jhgpio_get(struct jhgpio *g, struct gpio_pin *p)
{
    int i = slot(p->gpio);
    if (i < 0) return -1;
    unsigned int en = byte_of(g, DOEN, p->gpio), out = byte_of(g, DOUT, p->gpio);
    unsigned int cfg = g->read(PADCFG + 4 * p->gpio);
    unsigned int fn = g->read(header[i].fsel) >> header[i].fshift & 3U;
    p->header = header[i].pin;
    p->flags = 0;
    if (fn || en > 1 || (en == 0 && out > 1)) p->flags |= GPIO_OTHER;
    else if (en == 0) p->flags |= GPIO_OUTPUT;
    else if (cfg & PAD_IE) p->flags |= GPIO_INPUT;
    if (cfg & PAD_PU) p->flags |= GPIO_PULLUP;
    if (cfg & PAD_PD) p->flags |= GPIO_PULLDOWN;
    p->value = (long)(g->read(GPIOIN + 4 * (p->gpio / 32)) >> (p->gpio % 32) & 1U);
    return 0;
}

/* the pad a plain GPIO again (function 0) */
static void gpio_function(struct jhgpio *g, int i)
{
    long off = header[i].fsel;
    g->write(off, g->read(off) & ~(3U << header[i].fshift));
}

int jhgpio_config(struct jhgpio *g, long gpio, long flags)
{
    int i = slot(gpio);
    long dir = flags & (GPIO_INPUT | GPIO_OUTPUT), pull = flags & (GPIO_PULLUP | GPIO_PULLDOWN);
    if (i < 0 || (dir != GPIO_INPUT && dir != GPIO_OUTPUT) || pull == (GPIO_PULLUP | GPIO_PULLDOWN) ||
        (flags & ~(GPIO_INPUT | GPIO_OUTPUT | GPIO_PULLUP | GPIO_PULLDOWN)))
        return -1;
    unsigned int bias = (pull & GPIO_PULLUP ? PAD_PU : 0) | (pull & GPIO_PULLDOWN ? PAD_PD : 0);
    gpio_function(g, i);
    if (dir == GPIO_INPUT) {
        pad(g, gpio, PAD_PU | PAD_PD, PAD_IE | PAD_SMT | bias);
        set_byte(g, DOEN, gpio, 1);
        set_byte(g, DOUT, gpio, 0);
    } else {
        unsigned int level = byte_of(g, DOUT, gpio) == 1 ? 1 : 0;   /* keep a level it had */
        set_byte(g, DOUT, gpio, level);
        set_byte(g, DOEN, gpio, 0);
        /* the input stays on, so a read gives the pad's own level back */
        pad(g, gpio, PAD_PU | PAD_PD | PAD_SMT, PAD_IE | bias);
    }
    return 0;
}

int jhgpio_set(struct jhgpio *g, long gpio, long value)
{
    int i = slot(gpio);
    if (i < 0 || (value != 0 && value != 1)) return -1;
    if (byte_of(g, DOEN, gpio) != 0) {          /* not an output yet: becomes one */
        gpio_function(g, i);
        pad(g, gpio, PAD_PU | PAD_PD | PAD_SMT, PAD_IE);
    }
    set_byte(g, DOUT, gpio, (unsigned int)value);
    set_byte(g, DOEN, gpio, 0);
    return 0;
}

/* Linux's packing (pinctrl-starfive-jh7110.c): din 31-24, dout 23-16,
 * doen 15-10, function 9-8, pin 7-0. GPI_NONE (255) routes no input. */
void jhgpio_pinmux(struct jhgpio *g, unsigned int v, unsigned int pad_set, unsigned int pad_clear)
{
    long pin = v & 0xffU;
    unsigned int din = v >> 24 & 0xffU, dout = v >> 16 & 0x7fU, doen = v >> 10 & 0x3fU, fn = v >> 8 & 3U;
    if (pin >= 64) return;
    set_byte(g, DOUT, pin, dout);
    set_byte(g, DOEN, pin, doen);
    if (din != 255) set_byte(g, GPI, din, (unsigned int)(pin + 2));
    int i = slot(pin);
    if (i >= 0) {
        long off = header[i].fsel;
        g->write(off, (g->read(off) & ~(3U << header[i].fshift)) | fn << header[i].fshift);
    }
    long pc = PADCFG + 4 * pin;
    g->write(pc, (g->read(pc) & ~pad_clear) | pad_set);
}
