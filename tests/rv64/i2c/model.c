/* a DesignWare I2C master and two devices behind it, for dwi2c.c: a
 * device is 256 registers with an address pointer that a write's first
 * byte sets and every byte moves on (an EEPROM, a PMIC); nothing else
 * answers. The RX FIFO holds 8 bytes: overrunning it fails the test. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "dwi2c.h"

static unsigned int reg[0x100 / 4];
static int enabled, tar, started, ptr_set, aborted, stopdet, abort_src;
static unsigned char dev[128][256];
static int present[128], ptr[128];
static unsigned char rx[8];
static int rxn;
static long now;

static long us(void) { return now += 5; }

static unsigned int rd(long off)
{
    switch (off) {
    case 0x9c: return (unsigned int)enabled;              /* IC_ENABLE_STATUS */
    case 0x70: return 2 | (started ? 1 : 0);              /* TFNF, ACTIVITY */
    case 0x78: return (unsigned int)rxn;                  /* RXFLR */
    case 0x10: {                                          /* DATA_CMD: a byte off the RX FIFO */
        assert(rxn > 0);
        unsigned int v = rx[0];
        memmove(rx, rx + 1, (size_t)--rxn);
        return v;
    }
    case 0x34: return (aborted ? 0x40U : 0) | (stopdet ? 0x200U : 0);
    case 0x80: return (unsigned int)abort_src;
    case 0x54: aborted = 0; return 0;
    case 0x60: stopdet = 0; return 0;
    case 0x40: aborted = stopdet = 0; return 0;
    }
    return reg[off / 4];
}

static void wr(long off, unsigned int v)
{
    if (off == 0x6c) { enabled = (int)(v & 1); return; }
    if (off == 0x04) { assert(!enabled); tar = (int)v; return; }   /* IC_TAR only while off */
    if (off != 0x10) { reg[off / 4] = v; return; }
    assert(enabled);
    if (aborted) return;                                  /* the FIFO was flushed */
    if (!started || (v & 0x400)) {                        /* START or RESTART: the address goes out */
        if (!present[tar]) { aborted = 1; abort_src = 1; started = 0; return; }
        if (!started) ptr_set = 0;
        started = 1;
    }
    if (v & 0x100) {                                      /* a read */
        assert(rxn < 8);
        rx[rxn++] = dev[tar][ptr[tar]++ & 255];
    } else if (!ptr_set) { ptr[tar] = (int)(v & 255); ptr_set = 1; }
    else dev[tar][ptr[tar]++ & 255] = (unsigned char)v;
    if (v & 0x200) { started = 0; stopdet = 1; }
}

int main(void)
{
    struct dwi2c b = { rd, wr, us, -1 };
    present[0x50] = present[0x36] = 1;
    for (int i = 0; i < 256; i++) dev[0x50][i] = (unsigned char)(i * 7 + 1);
    assert(dwi2c_init(&b) == 0 && enabled && reg[0] == 0x63);

    unsigned char w[4], r[300];
    /* a register read: its number, then 20 bytes (more than the FIFO) */
    w[0] = 0x10;
    assert(dwi2c_xfer(&b, 0x50, w, 1, r, 20) == 0 && tar == 0x50);
    for (int i = 0; i < 20; i++) assert(r[i] == (unsigned char)((0x10 + i) * 7 + 1));
    /* a write, read back */
    w[0] = 0x14; w[1] = 0xaa; w[2] = 0x55;
    assert(dwi2c_xfer(&b, 0x36, w, 3, 0, 0) == 0 && dev[0x36][0x14] == 0xaa && dev[0x36][0x15] == 0x55);
    w[0] = 0x14;
    assert(dwi2c_xfer(&b, 0x36, w, 1, r, 2) == 0 && r[0] == 0xaa && r[1] == 0x55);
    /* nobody there: no acknowledge, and the next transaction works */
    assert(dwi2c_xfer(&b, 0x42, 0, 0, r, 1) == -1);
    assert(dwi2c_xfer(&b, 0x50, 0, 0, r, 1) == 0);
    /* a scan finds the two */
    int found = 0;
    for (int a = 8; a < 0x78; a++) if (dwi2c_xfer(&b, a, 0, 0, r, 1) == 0) found += a;
    assert(found == 0x50 + 0x36);
    /* refused: nothing to do, a bad address */
    assert(dwi2c_xfer(&b, 0x50, 0, 0, 0, 0) < 0 && dwi2c_xfer(&b, 200, w, 1, 0, 0) < 0);
    puts("ok   rv64i2c: register reads past the FIFO, writes read back, no-acknowledge and recovery, a scan");
    return 0;
}
