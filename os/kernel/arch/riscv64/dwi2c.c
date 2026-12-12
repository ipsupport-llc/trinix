/* dwi2c.c - a Synopsys DesignWare I2C master (the JH7110's I2C0..6), as
 * the databook and Linux's i2c-designware-master.c drive it: polled, one
 * transaction a call. Plain C over register accessors, so
 * tests/rv64/i2c runs it against a model on the host.
 *
 * A transaction: the target address (IC_TAR, written while the
 * controller is off), the bytes to write through IC_DATA_CMD, then read
 * commands (CMD_READ, the first with RESTART when bytes were written),
 * STOP on the last command; received bytes come out of the RX FIFO while
 * more read commands go in, so a long read never overruns it. The end:
 * STOP_DET, or TX_ABRT with IC_TX_ABRT_SOURCE saying why (bits 0-3 no
 * acknowledge of the address). Bounded by time: a stuck bus gives up. */
#include "dwi2c.h"

#define IC_CON 0x00
#define IC_TAR 0x04
#define IC_DATA_CMD 0x10
#define IC_SS_SCL_HCNT 0x14
#define IC_SS_SCL_LCNT 0x18
#define IC_INTR_MASK 0x30
#define IC_RAW_INTR_STAT 0x34
#define IC_CLR_INTR 0x40
#define IC_CLR_TX_ABRT 0x54
#define IC_CLR_STOP_DET 0x60
#define IC_ENABLE 0x6c
#define IC_STATUS 0x70
#define IC_TXFLR 0x74
#define IC_RXFLR 0x78
#define IC_TX_ABRT_SOURCE 0x80
#define IC_ENABLE_STATUS 0x9c

#define CMD_READ 0x100
#define CMD_STOP 0x200
#define CMD_RESTART 0x400
#define ST_ACTIVITY 1
#define ST_TFNF 2
#define RAW_TX_ABRT 0x40
#define RAW_STOP_DET 0x200
#define ABRT_NOACK_ADDR 0xfU                /* 7-bit and 10-bit address NACKs */
#define FIFO 8                              /* commands in flight: within any DW FIFO */

static int enable(struct dwi2c *b, int on)
{
    b->write(IC_ENABLE, (unsigned int)on);
    long until = b->us() + 10000;
    while ((int)(b->read(IC_ENABLE_STATUS) & 1) != on)
        if (b->us() > until) return -1;
    return 0;
}

int dwi2c_init(struct dwi2c *b)
{
    b->tar = -1;
    if (enable(b, 0) < 0) return -1;
    b->write(IC_CON, 0x63);                 /* master, standard speed, restart on, slave off */
    b->write(IC_SS_SCL_HCNT, 250);          /* 100 kHz or slower from up to 50 MHz */
    b->write(IC_SS_SCL_LCNT, 300);
    b->write(IC_INTR_MASK, 0);
    (void)b->read(IC_CLR_INTR);
    return enable(b, 1);
}

/* the end of a transaction: 0, or the abort's reason */
static int finish(struct dwi2c *b, long until)
{
    for (;;) {
        unsigned int raw = b->read(IC_RAW_INTR_STAT);
        if (raw & RAW_TX_ABRT) {
            unsigned int why = b->read(IC_TX_ABRT_SOURCE);
            (void)b->read(IC_CLR_TX_ABRT);
            (void)b->read(IC_CLR_STOP_DET);
            return why & ABRT_NOACK_ADDR ? -1 : -2;
        }
        if (raw & RAW_STOP_DET) {
            (void)b->read(IC_CLR_STOP_DET);
            return 0;
        }
        if (b->us() > until) return -3;
    }
}

int dwi2c_xfer(struct dwi2c *b, int addr, const unsigned char *w, int wn, unsigned char *r, int rn)
{
    if (addr < 0 || addr > 127 || wn < 0 || rn < 0 || (!wn && !rn)) return -2;
    if (addr != b->tar) {
        if (enable(b, 0) < 0) return -3;
        b->write(IC_TAR, (unsigned int)addr);
        if (enable(b, 1) < 0) return -3;
        b->tar = addr;
    }
    (void)b->read(IC_CLR_INTR);
    while (b->read(IC_RXFLR)) (void)b->read(IC_DATA_CMD);   /* a stale byte would shift the reply */
    long until = b->us() + 20000 + 300L * (wn + rn);        /* 100 kHz: some 90 us a byte */
    for (int i = 0; i < wn; i++) {
        while (!(b->read(IC_STATUS) & ST_TFNF)) {
            if (b->read(IC_RAW_INTR_STAT) & RAW_TX_ABRT) return finish(b, until);
            if (b->us() > until) return -3;
        }
        b->write(IC_DATA_CMD, (unsigned int)w[i] | (i == wn - 1 && !rn ? CMD_STOP : 0));
    }
    int sent = 0, got = 0;
    while (got < rn) {
        if (sent < rn && sent - got < FIFO && (b->read(IC_STATUS) & ST_TFNF)) {
            unsigned int cmd = CMD_READ;
            if (sent == 0 && wn) cmd |= CMD_RESTART;
            if (sent == rn - 1) cmd |= CMD_STOP;
            b->write(IC_DATA_CMD, cmd);
            sent++;
            continue;
        }
        if (b->read(IC_RXFLR)) {
            r[got++] = (unsigned char)(b->read(IC_DATA_CMD) & 0xff);
            continue;
        }
        if (b->read(IC_RAW_INTR_STAT) & RAW_TX_ABRT) return finish(b, until);
        if (b->us() > until) return -3;
    }
    return finish(b, until);
}
