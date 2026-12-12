/* the PWM timers (ptcpwm.c) and the SPI master (pl022.c) against models
 * of their registers: the PTC's counts for a period and a high time; the
 * PL022 with MOSI wired to MISO, an 8-byte receive FIFO that must never
 * overflow, and the divisors it picks. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ptcpwm.h"
#include "pl022.h"

static unsigned int ptc[0x40 / 4];
static unsigned int ptc_rd(long off) { return ptc[off / 4]; }
static void ptc_wr(long off, unsigned int v) { ptc[off / 4] = v; }

static unsigned int spi[0x30 / 4];
static unsigned char rxq[8];
static int rxn, maxrx;
static long now;
static long us(void) { return now += 1; }
static unsigned int spi_rd(long off)
{
    if (off == 0x0c) return 2U | (rxn ? 4U : 0);           /* TNF always, RNE */
    if (off == 0x08) {
        assert(rxn > 0);
        unsigned int v = rxq[0];
        memmove(rxq, rxq + 1, (size_t)--rxn);
        return v;
    }
    return spi[off / 4];
}
static void spi_wr(long off, unsigned int v)
{
    if (off == 0x08) {                                   /* a frame: MOSI comes back on MISO */
        assert(spi[0x04 / 4] & 2);                       /* only while enabled */
        assert(rxn < 8);
        rxq[rxn++] = (unsigned char)v;
        if (rxn > maxrx) maxrx = rxn;
        return;
    }
    spi[off / 4] = v;
}

int main(void)
{
    struct ptcpwm p = { ptc_rd, ptc_wr };
    long period, duty;
    int on;
    /* 1 ms, 25% from 49.5 MHz: LRC 49500, high 12375 counts, HRC 37125 */
    assert(ptcpwm_set(&p, 1, 49500000, 1000000, 250000, 1) == 0);
    assert(ptc[(0x10 + 8) / 4] == 49500 && ptc[(0x10 + 4) / 4] == 37125 && (ptc[(0x10 + 12) / 4] & 9) == 9);
    assert(ptc[8 / 4] == 0);                             /* channel 0 untouched */
    ptcpwm_get(&p, 1, 49500000, &period, &duty, &on);
    assert(on && period == 1000000 && duty == 250000);
    assert(ptcpwm_set(&p, 1, 49500000, 1000000, 250000, 0) == 0 && !(ptc[(0x10 + 12) / 4] & 9));
    assert(ptcpwm_set(&p, 0, 49500000, 100000000000L, 1, 1) < 0);   /* 100 s: beyond 32 bits */
    assert(ptcpwm_set(&p, 0, 49500000, 20, 10, 1) < 0);           /* 20 ns: one count */
    assert(ptcpwm_set(&p, 0, 49500000, 1000, 2000, 1) < 0);       /* high longer than the cycle */

    struct pl022 s = { spi_rd, spi_wr, us };
    unsigned char tx[100], rx[100];
    for (int i = 0; i < 100; i++) tx[i] = (unsigned char)(i * 3 + 1);
    assert(pl022_xfer(&s, 49500000, 3, 1000000, tx, rx, 100) == 0);
    assert(!memcmp(tx, rx, 100) && maxrx <= 8 && !(spi[0x04 / 4] & 2));
    assert((spi[0] & 0xc0) == 0xc0 && (spi[0] & 15) == 7);  /* mode 3: SPO and SPH; 8 bits */
    long hz = pl022_hz(49500000, 1000000);
    assert(hz <= 1000000 && hz > 900000);
    assert(pl022_hz(49500000, 100000000) <= 24750000);     /* CPSDVSR 2 at least: rate / 2 */
    assert(pl022_hz(49500000, 1000) >= 760);                /* the slowest: rate / (254 * 256) */
    assert(pl022_xfer(&s, 49500000, 4, 1000000, tx, rx, 1) < 0);
    puts("ok   rv64periph: PWM counts for a period and a high time, limits; SPI full duplex past the FIFO, modes, divisors");
    return 0;
}
