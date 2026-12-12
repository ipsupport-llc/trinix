/* the JH7110 SYS GPIO block as an array of registers, behind jhgpio.c:
 * the header's pins only, inputs and outputs with their pulls, a
 * peripheral's pin seen as one, levels from GPIOIN (an output's own
 * level, an input's from the model's "wire") */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/gpio.h>
#include "jhgpio.h"

static unsigned int reg[0x300 / 4];
static unsigned long long wire;            /* what drives each input pad from outside */

static int doen(int g) { return reg[(0x000 + 4 * (g / 4)) / 4] >> (8 * (g % 4)) & 0xff; }
static int dout(int g) { return reg[(0x040 + 4 * (g / 4)) / 4] >> (8 * (g % 4)) & 0xff; }

/* GPIOIN: an enabled output reads its level, an input the wire (with
 * its pull when nothing drives it: the model's wire is always driven) */
static void levels(void)
{
    if (!(reg[0xdc / 4] & 1)) { reg[0x118 / 4] = reg[0x11c / 4] = 0; return; }   /* GPIOEN off: nothing reads */
    for (int g = 0; g < 64; g++) {
        int ie = reg[(0x120 + 4 * g) / 4] & 1, lvl = doen(g) == 0 ? dout(g) & 1 : (int)(wire >> g & 1);
        unsigned int *w = &reg[(0x118 + 4 * (g / 32)) / 4];
        if (ie && lvl) *w |= 1U << (g % 32);
        else *w &= ~(1U << (g % 32));
    }
}

static unsigned int rd(long off) { assert(off >= 0 && off < 0x300 && off % 4 == 0); levels(); return reg[off / 4]; }
static void wr(long off, unsigned int v)
{
    assert(off >= 0 && off < 0x300 && off % 4 == 0);
    assert(off != 0x118 && off != 0x11c);   /* GPIOIN is read only */
    reg[off / 4] = v;
}

int main(void)
{
    struct jhgpio g = { rd, wr };
    struct gpio_pin p;
    jhgpio_start(&g);
    assert(reg[0xdc / 4] == 1 && reg[0x100 / 4] == 0 && reg[0x104 / 4] == 0);
    /* reset values: every pin's output disabled (1), DOUT 0 */
    for (int i = 0; i < 16; i++) reg[i] = 0x01010101U;
    /* the header: 26 pins in header order, no console pins */
    int n = 0;
    long last = -1, prevpin = 0;
    for (long gp = jhgpio_next(-1); gp >= 0; gp = jhgpio_next(gp), n++) {
        assert(gp != 5 && gp != 6);
        assert(jhgpio_header(gp) > prevpin);
        prevpin = jhgpio_header(gp);
        last = gp;
    }
    assert(n == 26 && last == 44 && jhgpio_header(44) == 40 && jhgpio_header(58) == 3);
    p.gpio = 5;
    assert(jhgpio_get(&g, &p) < 0 && jhgpio_config(&g, 5, GPIO_OUTPUT) < 0 && jhgpio_set(&g, 6, 1) < 0);
    p.gpio = 20;
    assert(jhgpio_get(&g, &p) < 0);

    /* an output: driven, and read back at its pad */
    assert(jhgpio_set(&g, 44, 1) == 0);
    p.gpio = 44;
    assert(jhgpio_get(&g, &p) == 0 && p.header == 40 && p.flags == GPIO_OUTPUT && p.value == 1);
    assert(jhgpio_set(&g, 44, 0) == 0 && jhgpio_get(&g, &p) == 0 && p.value == 0);
    assert(jhgpio_set(&g, 44, 2) < 0);

    /* an input with a pull-up reads the wire */
    assert(jhgpio_config(&g, 40, GPIO_INPUT | GPIO_PULLUP) == 0);
    p.gpio = 40;
    wire = 1ULL << 40;
    assert(jhgpio_get(&g, &p) == 0 && p.flags == (GPIO_INPUT | GPIO_PULLUP) && p.value == 1);
    wire = 0;
    assert(jhgpio_get(&g, &p) == 0 && p.value == 0);
    assert(jhgpio_config(&g, 40, GPIO_INPUT | GPIO_PULLUP | GPIO_PULLDOWN) < 0);
    assert(jhgpio_config(&g, 40, GPIO_INPUT | GPIO_OUTPUT) < 0);
    /* back to an output: pulls off, the level it was given before kept */
    assert(jhgpio_set(&g, 40, 1) == 0 && jhgpio_config(&g, 40, GPIO_INPUT) == 0);
    assert(jhgpio_config(&g, 40, GPIO_OUTPUT) == 0 && jhgpio_get(&g, &p) == 0 && p.flags == GPIO_OUTPUT);

    /* a pin a peripheral has (DOUT routes a signal, function 1): other,
     * and a configuration makes it a GPIO again */
    reg[(0x040 + 4 * (57 / 4)) / 4] = (reg[(0x040 + 4 * (57 / 4)) / 4] & ~(0xffU << 8)) | 9U << 8;
    reg[(0x000 + 4 * (57 / 4)) / 4] &= ~(0xffU << 8);
    reg[0x2ac / 4] |= 1U << 12;
    p.gpio = 57;
    assert(jhgpio_get(&g, &p) == 0 && (p.flags & GPIO_OTHER));
    assert(jhgpio_config(&g, 57, GPIO_INPUT) == 0 && jhgpio_get(&g, &p) == 0 && p.flags == GPIO_INPUT);
    assert(!(reg[0x2ac / 4] >> 12 & 3));
    /* the neighbours were not touched */
    p.gpio = 56;
    assert(jhgpio_get(&g, &p) == 0 && !(p.flags & GPIO_OUTPUT));
    /* the board's tree gives I2C0 these pinmux cells (GPIO57 clock,
     * GPIO58 data: doen 5/6, dout low, din 9/10), no bias, input and
     * Schmitt trigger on */
    jhgpio_pinmux(&g, 0x09001439U, 1U | 64U, 8U | 16U);
    jhgpio_pinmux(&g, 0x0a00183aU, 1U | 64U, 8U | 16U);
    assert(doen(57) == 5 && dout(57) == 0 && doen(58) == 6 && dout(58) == 0);
    assert((reg[(0x080 + 4 * (9 / 4)) / 4] >> 8 & 0xff) == 59 && (reg[(0x080 + 4 * (10 / 4)) / 4] >> 16 & 0xff) == 60);
    assert((reg[(0x120 + 4 * 57) / 4] & (1U | 8U | 16U | 64U)) == (1U | 64U));
    p.gpio = 58;
    assert(jhgpio_get(&g, &p) == 0 && (p.flags & GPIO_OTHER));
    puts("ok   rv64gpio: the header's 26 pins (not the console's), outputs read back, inputs with pulls, a peripheral's pin taken back, I2C0's pinmux from the tree");
    return 0;
}
