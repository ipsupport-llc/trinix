/* DesignWare MSHC SD card protocol, and data through the FIFO (PIO) or
 * the internal DMA (IDMAC). The board layer supplies MMIO and keeps the
 * firmware's source clock, power and pinmux.
 *
 * PIO moves each word by hand: the FIFO watermark comes every half FIFO
 * (16 words on the JH7110, whose device tree says 32), so a request that
 * sleeps for it (the interrupt path) wakes thousands of times a
 * megabyte. The IDMAC walks a chain of descriptors over the whole
 * request and the request waits once, for DATA_DONE. Its buffer is a
 * bounce buffer of the board layer's, so the cache lines the device
 * owns are never the caller's. Register layout: the Synopsys DW MSHC
 * databook, as the Linux and U-Boot drivers read it. */
#include "dwmmc.h"

static int fifo_io(struct dw_mmc *h, unsigned char *buf, int bytes, int write);
static int switch_high_speed(struct dw_mmc *h);

/* n bytes, eight at a time where both are aligned (a 256 KiB request's
 * copy into the bounce buffer byte by byte took longer than it had to);
 * none when they are the same buffer (a caller that filled it) */
static void copy(unsigned char *dst, const unsigned char *src, int n)
{
    if (dst == src) return;
    int i = 0;
    if (((unsigned long)dst | (unsigned long)src) % 8 == 0)
        for (; i + 8 <= n; i += 8) *(unsigned long *)(dst + i) = *(const unsigned long *)(src + i);
    for (; i < n; i++) dst[i] = src[i];
}

#define CTRL       0x00
#define POWER      0x04
#define CLKDIV     0x08
#define CLKSRC     0x0c
#define CLKENA     0x10
#define TIMEOUT    0x14
#define CTYPE      0x18
#define BLKSIZE    0x1c
#define BYTCNT     0x20
#define INTMASK    0x24
#define CMDARG     0x28
#define CMD        0x2c
#define RESP0      0x30
#define RESP1      0x34
#define RESP2      0x38
#define RESP3      0x3c
#define MASKED     0x40
#define EVENTS     0x44
#define STATUS     0x48
#define FIFOTH     0x4c
#define VERSION    0x6c
#define HCON       0x70
#define UHS        0x74
#define BMOD       0x80
#define PLDMND     0x84
#define DBADDR     0x88             /* DBADDRL with 64-bit addresses, DBADDRU at 0x8c */
#define CARDTHR    0x100
#define IDSTS32    0x8c
#define IDINTEN32  0x90
#define IDSTS64    0x90
#define IDINTEN64  0x94

#define CMD_RESP   (1U << 6)
#define CMD_LONG   (1U << 7)
#define CMD_CRC    (1U << 8)
#define CMD_DATA   (1U << 9)
#define CMD_WRITE  (1U << 10)
#define CMD_WAIT   (1U << 13)
#define CMD_STOP   (1U << 14)
#define CMD_INIT   (1U << 15)
#define CMD_CLOCK  (1U << 21)
#define CMD_HOLD   (1U << 29)
#define CMD_START  (1U << 31)
#define RESP_R1    (CMD_RESP | CMD_CRC)
#define RESP_R2    (RESP_R1 | CMD_LONG)

#define RESP_ERR   (1U << 1)
#define CMD_DONE   (1U << 2)
#define DATA_DONE  (1U << 3)
#define TX_READY   (1U << 4)
#define RX_READY   (1U << 5)
#define FIFO_IRQS  (TX_READY | RX_READY)
#define RESP_CRC   (1U << 6)
#define RESP_TO    (1U << 8)
#define LOCK_ERR   (1U << 12)
#define DATA_ERR   ((1U << 7) | (31U << 9) | (1U << 15))
#define CARD_BUSY  (1U << 9)
#define R1_ERRORS  0xfff9a008U
#define R1_ILLEGAL (1U << 22)
#define R1_STATE_READY 0x1f00U
#define R1_TRAN_READY  0x0900U
#define SD_OCR     0x00ff8000U
#define SD_CCS     (1U << 30)
#define SD_READY   (1U << 31)
#define RESET_ALL  7U
#define RESET_FIFO 2U
#define INT_ENABLE (1U << 4)
#define RESET_DMA  4U
#define DMA_ENABLE (1U << 5)         /* CTRL: the DMA interface, with USE_IDMAC the internal one */
#define USE_IDMAC  (1U << 25)
#define BMOD_SWRESET 1U
#define BMOD_FB    (1U << 1)
#define BMOD_DE    (1U << 7)
#define IDS_TI     1U               /* IDSTS: transmit done */
#define IDS_RI     2U               /* receive done */
#define IDS_FBE    4U               /* bus error */
#define IDS_DU     16U              /* a descriptor the IDMAC does not own */
#define IDS_CES    32U              /* card error summary */
#define IDS_NIS    256U
#define IDS_AIS    512U
#define IDS_ERRORS (IDS_FBE | IDS_DU | IDS_CES | IDS_AIS)
#define DES_DIC    2U               /* descriptor flags: no interrupt on this one */
#define DES_LD     4U               /* the last */
#define DES_FS     8U               /* the first */
#define DES_CH     16U              /* the next address is a descriptor */
#define DES_OWN    (1U << 31)
#define DES_MAX    4096             /* bytes a descriptor carries here */
#define CMD_ERRORS (RESP_ERR | RESP_CRC | RESP_TO | LOCK_ERR)

/* Leave raw events latched for the request owner, including a data
 * completion that arrives before it has consumed CMD_DONE. */
int dw_mmc_irq(struct dw_mmc *h)
{
    int idmac = h->dma_ready && (h->read(h->dma64 ? IDSTS64 : IDSTS32) & IDS_ERRORS);
    if (!h->read(MASKED) && !idmac) return 0;
    h->write(INTMASK, 0);
    if (idmac) h->write(h->dma64 ? IDINTEN64 : IDINTEN32, 0);
    return 1;
}

/* note why a transfer failed (the first reason only) and fail */
static int failed(struct dw_mmc *h, const char *why, int done, int words)
{
    if (!h->fail) {
        h->fail = why;
        h->fail_events = h->read(EVENTS);
        h->fail_status = h->read(STATUS);
        h->fail_idsts = h->dma_ready ? h->read(h->dma64 ? IDSTS64 : IDSTS32) : 0;
        h->fail_done = done;
        h->fail_words = words;
    }
    return -1;
}

static void pause(struct dw_mmc *h, unsigned int events)
{
    if (!h->pause) return;
    h->write(INTMASK, events);
    if (!(h->read(EVENTS) & events)) h->pause(events);
    h->write(INTMASK, 0);
}

static int wait_clear(struct dw_mmc *h, int reg, unsigned int mask, long ms)
{
    long start = h->ms();
    do {
        if (!(h->read(reg) & mask)) return 0;
        pause(h, 0);
    } while (h->ms() - start < ms);
    return -1;
}

static int update_clock(struct dw_mmc *h)
{
    h->write(EVENTS, LOCK_ERR);
    h->write(CMD, CMD_START | CMD_WAIT | CMD_CLOCK);
    if (wait_clear(h, CMD, CMD_START, 100) < 0) return -1;
    return h->read(EVENTS) & LOCK_ERR ? -1 : 0;
}

static int set_clock(struct dw_mmc *h, long hz)
{
    /* the card's clock is the CIU's / (2 * div), or the CIU's itself
     * (div 0) when that is not above hz */
    long div = hz >= h->clock_hz ? 0 : (h->clock_hz + 2 * hz - 1) / (2 * hz);
    if (div < 0 || div > 255) return -1;
    h->write(CLKENA, 0);
    h->write(CLKSRC, 0);
    if (update_clock(h) < 0) return -1;
    h->write(CLKDIV, (unsigned int)div);
    if (update_clock(h) < 0) return -1;
    h->write(CLKENA, 1);
    return update_clock(h);
}

/* -2 is a card response timeout, which distinguishes pre-v2 SD cards
 * whose CMD8 is unanswered. No other failure permits that fallback. */
static int command(struct dw_mmc *h, unsigned int cmd, unsigned int arg)
{
    if (wait_clear(h, CMD, CMD_START, 100) < 0) return failed(h, "controller busy before a command", 0, 0);
    h->write(EVENTS, ~0U);
    h->write(CMDARG, arg);
    h->write(CMD, cmd | CMD_START | CMD_HOLD);
    unsigned int errors = CMD_ERRORS | ((cmd & CMD_DATA) ? DATA_ERR : 0);
    long start = h->ms();
    do {
        unsigned int event = h->read(EVENTS);
        if (event & (errors & ~RESP_TO)) return failed(h, "command error", 0, 0);
        if (event & RESP_TO) return -2;
        if (event & CMD_DONE) return 0;
        pause(h, CMD_DONE | errors);
    } while (h->ms() - start < 150);
    return failed(h, "no command completion in 150 ms", 0, 0);
}

static int r1(struct dw_mmc *h, unsigned int cmd, unsigned int arg)
{
    if (command(h, cmd | RESP_R1, arg) < 0) return -1;
    return h->read(RESP0) & R1_ERRORS ? -1 : 0;
}

static int app(struct dw_mmc *h)
{
    if (r1(h, 55, h->rca) < 0) return -1;
    return h->read(RESP0) & (1U << 5) ? 0 : -1;
}

/* Ready for another command that moves data, including after a write. */
static int card_ready(struct dw_mmc *h)
{
    if (wait_clear(h, STATUS, CARD_BUSY, 1000) < 0) return failed(h, "card busy for 1 s after a write", 0, 0);
    long start = h->ms();
    do {
        if (r1(h, 13, h->rca) < 0) return failed(h, "CMD13 failed", 0, 0);
        if ((h->read(RESP0) & R1_STATE_READY) == R1_TRAN_READY) return 0;
        pause(h, 0);
    } while (h->ms() - start < 1000);
    return failed(h, "card not back in transfer state in 1 s", 0, 0);
}

static unsigned long card_size(struct dw_mmc *h)
{
    unsigned int hi = h->read(RESP2), lo = h->read(RESP1);
    unsigned int structure = h->read(RESP3) >> 30;
    if (h->high_capacity && structure == 1)
        return (1UL + ((hi & 63) << 16 | lo >> 16)) * 1024;
    if (h->high_capacity || structure != 0) return 0;
    unsigned int len = hi >> 16 & 15;
    if (len < 9 || len > 11) return 0;
    unsigned int size = (hi & 1023) << 2 | lo >> 30;
    unsigned int mult = lo >> 15 & 7;
    return (1UL + size) << (len + mult + 2 - 9);
}

int dw_mmc_init(struct dw_mmc *h)
{
    h->sectors = 0;
    h->rca = 0;
    h->single_only = 0;
    h->hs = h->hs_card = h->slowed = 0;
    h->write(INTMASK, 0);
    h->write(CTRL, RESET_ALL);
    if (wait_clear(h, CTRL, RESET_ALL, 100) < 0) return -1;
    /* Only 32-bit FIFO implementations are used on this board. */
    if (((h->read(HCON) >> 7) & 7) != 1 || h->fifo_depth < 2 || h->fifo_depth > 4096) return -1;
    unsigned int version = h->read(VERSION) & 0xffff;
    h->fifo = version >= 0x240a ? 0x200 : 0x100;
    if (version >= 0x240a) h->write(CARDTHR, 0);
    h->write(BMOD, 0);
    h->write(POWER, 1);
    h->write(UHS, 0);                 /* 3.3 V, single data rate */
    h->write(CTYPE, 0);
    h->write(TIMEOUT, ~0U);
    h->write(FIFOTH, (unsigned int)((h->fifo_depth / 2 - 1) << 16 | h->fifo_depth / 2));
    if (set_clock(h, 400000) < 0 || command(h, CMD_INIT, 0) < 0) return -1;
    int rc = command(h, 8 | RESP_R1, 0x1aa);
    if (rc != -2 && (rc < 0 || (h->read(RESP0) & 0xfff) != 0x1aa)) return -1;
    unsigned int ocr, request = SD_OCR | (rc == 0 ? SD_CCS : 0);
    long start = h->ms();
    do {
        if (app(h) < 0 || command(h, 41 | CMD_RESP, request) < 0) return -1;
        ocr = h->read(RESP0);
        if (!(ocr & SD_OCR)) return -1;
        if (ocr & SD_READY) break;
    } while (h->ms() - start < 1500);
    if (!(ocr & SD_READY)) return -1;
    h->high_capacity = (ocr & SD_CCS) != 0;

    if (command(h, 2 | RESP_R2, 0) < 0 || command(h, 3 | RESP_R1, 0) < 0) return -1;
    unsigned int rca = h->read(RESP0);
    if ((rca & 0xe000) || !(rca >> 16)) return -1;
    h->rca = rca & 0xffff0000U;
    if (command(h, 9 | RESP_R2, h->rca) < 0) return -1;
    unsigned long sectors = card_size(h);
    if (!sectors || r1(h, 7, h->rca) < 0 || card_ready(h) < 0) return -1;
    if (!h->high_capacity && r1(h, 16, SD_SECTOR_SIZE) < 0) return -1;
    if (h->wide) {
        if (app(h) < 0 || r1(h, 6, 2) < 0) return -1;
        h->write(CTYPE, 1);
    }
    /* The card goes to high speed timing now (it works at 25 MHz too);
     * the clock goes to 50 MHz once the IDMAC moves the data: the CPU
     * draining the FIFO can fall behind, the controller then stops the
     * clock inside a block, and at 50 MHz that block fails its CRC. */
    h->hs_card = h->high_speed && h->wide && switch_high_speed(h) == 0;
    if (set_clock(h, 25000000) < 0) return -1;
    h->write(CTRL, INT_ENABLE);      /* INTMASK gates the PLIC signal */
    h->sectors = sectors;
    return 0;
}

/* SD high speed (50 MHz): CMD6 asks whether function 1 of group 1 is
 * there (mode 0), then switches to it (mode 1); each answers 64 bytes of
 * status. 0 when the card runs it now. */
static int switch_status(struct dw_mmc *h, unsigned int arg, unsigned char *st)
{
    h->write(BLKSIZE, 64);
    h->write(BYTCNT, 64);
    if (command(h, CMD_WAIT | CMD_DATA | RESP_R1 | 6, arg) < 0) return -1;
    if (h->read(RESP0) & R1_ERRORS) return -1;
    return fifo_io(h, st, 64, 0);
}

static int switch_high_speed(struct dw_mmc *h)
{
    unsigned char st[64];
    /* bits 415:400 the functions group 1 has (byte 13 bit 1: high
     * speed), bits 379:376 the one chosen (byte 16's low four) */
    if (switch_status(h, 0x00fffff1, st) < 0 || !(st[13] & 2)) return -1;
    if (switch_status(h, 0x80fffff1, st) < 0 || (st[16] & 15) != 1) return -1;
    return 0;
}

static unsigned int get_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | (unsigned int)p[1] << 8 |
           (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

static void put_le32(unsigned char *p, unsigned int value)
{
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)(value >> (8 * i));
}

static int fifo_io(struct dw_mmc *h, unsigned char *buf, int bytes, int write)
{
    int done = 0, words = bytes / 4;
    long start = h->ms(), progress = start;
    /* Cards can assert busy between blocks. Bound both a stalled FIFO
     * and the entire transfer. */
    long budget = bytes / SD_SECTOR_SIZE * 500L + 1000, now;
    do {
        unsigned int event = h->read(EVENTS);
        if (event & (DATA_ERR | LOCK_ERR)) return failed(h, "data error", done, words);
        if (write && (event & DATA_DONE) && done != words) return failed(h, "write data done early", done, words);
        if (event & FIFO_IRQS) h->write(EVENTS, event & FIFO_IRQS);
        /* On reads DATA_DONE can arrive with the final words still queued. */
        /* The device tree's fifo-depth can be below the FIFO's real depth
         * (the JH7110's says 32 and queues more): after the request slept
         * until the watermark interrupt, more words than that can wait. The
         * count is the controller's; only beyond any FIFO is it nonsense. */
        int count = (int)((h->read(STATUS) >> 17) & 0x1fff);
        if (count > 4096) return failed(h, "FIFO count beyond any FIFO", done, words);
        int n = write ? h->fifo_depth - count : count;
        if (n < 0) n = 0;
        if (n > words - done) n = words - done;
        for (int i = 0; i < n; i++, done++) {
            unsigned char *p = buf + 4 * done;
            if (write) h->write(h->fifo, get_le32(p));
            else put_le32(p, h->read(h->fifo));
        }
        if (n) progress = h->ms();
        if (event & DATA_DONE)
            return done == words && !(h->read(EVENTS) & (DATA_ERR | LOCK_ERR)) ? 0 :
                   failed(h, "data done with words missing or an error", done, words);
        unsigned int fifo = done == words ? 0 : write ? TX_READY : RX_READY;
        pause(h, fifo | DATA_DONE | DATA_ERR | LOCK_ERR);
        now = h->ms();
    } while (now - progress < 1000 && now - start < budget);
    return failed(h, now - progress >= 1000 ? "FIFO stalled for 1 s" : "transfer over its time budget", done, words);
}

/* the IDMAC, once a buffer is given: 0 when it is there and set up */
int dw_mmc_dma_start(struct dw_mmc *h)
{
    unsigned int hcon = h->read(HCON);
    if (!h->dma_buf || !h->desc || !h->dma_sync || h->dma_max < SD_SECTOR_SIZE ||
        ((hcon >> 16) & 3) != 0) {            /* the DMA interface field: 0 is the IDMAC */
        h->dma_ready = 0;
        return 0;
    }
    h->dma64 = (hcon >> 27) & 1;              /* ADDR_CONFIG */
    h->write(CTRL, INT_ENABLE | RESET_DMA | RESET_FIFO);
    if (wait_clear(h, CTRL, RESET_DMA | RESET_FIFO, 100) < 0) return 0;
    h->write(BMOD, BMOD_SWRESET);
    h->write(h->dma64 ? IDSTS64 : IDSTS32, ~0U);
    h->write(h->dma64 ? IDINTEN64 : IDINTEN32, 0);
    h->write(DBADDR, (unsigned int)h->desc_pa);
    if (h->dma64) h->write(DBADDR + 4, (unsigned int)(h->desc_pa >> 32));
    /* bursts of 8 words, the watermarks of the FIFO path */
    h->write(FIFOTH, 2U << 28 | (unsigned int)((h->fifo_depth / 2 - 1) << 16 | h->fifo_depth / 2));
    h->dma_ready = 1;
    if (h->hs_card && !h->slowed && set_clock(h, 50000000) == 0) h->hs = 1;
    return 1;
}

/* one descriptor: buffer pa of n bytes, the next one at next */
static void describe(struct dw_mmc *h, int i, unsigned long pa, int n, unsigned int flags, unsigned long next)
{
    unsigned int *d = h->desc + (h->dma64 ? 8 : 4) * i;
    if (h->dma64) {
        d[1] = 0;
        d[2] = (unsigned int)n;
        d[3] = 0;
        d[4] = (unsigned int)pa;
        d[5] = (unsigned int)(pa >> 32);
        d[6] = (unsigned int)next;
        d[7] = (unsigned int)(next >> 32);
    } else {
        d[1] = (unsigned int)n;
        d[2] = (unsigned int)pa;
        d[3] = (unsigned int)next;
    }
    d[0] = DES_OWN | DES_CH | flags;
}

/* the chain over the bounce buffer, the data in it for a write, and the
 * IDMAC started: the command that moves the data comes after */
static void dma_arm(struct dw_mmc *h, const unsigned char *buf, int bytes, int write)
{
    int n = (bytes + DES_MAX - 1) / DES_MAX, size = h->dma64 ? 32 : 16;
    for (int i = 0; i < n; i++) {
        int len = bytes - i * DES_MAX < DES_MAX ? bytes - i * DES_MAX : DES_MAX;
        unsigned int flags = (i == 0 ? DES_FS : 0) | (i == n - 1 ? DES_LD : DES_DIC);
        describe(h, i, h->dma_pa + (unsigned long)i * DES_MAX, len, flags,
                 i == n - 1 ? 0 : h->desc_pa + (unsigned long)(i + 1) * size);
    }
    if (write) copy(h->dma_buf, buf, bytes);
    h->dma_sync(h->desc_pa, (long)n * size);
    h->dma_sync(h->dma_pa, bytes);              /* a write's data out; a read's lines clean */
    int idsts = h->dma64 ? IDSTS64 : IDSTS32;
    h->write(idsts, ~0U);
    h->write(h->dma64 ? IDINTEN64 : IDINTEN32, 0);
    h->write(BMOD, BMOD_SWRESET);
    h->write(DBADDR, (unsigned int)h->desc_pa);
    if (h->dma64) h->write(DBADDR + 4, (unsigned int)(h->desc_pa >> 32));
    h->write(CTRL, INT_ENABLE | DMA_ENABLE | USE_IDMAC);
    h->write(BMOD, BMOD_DE | BMOD_FB);
    h->write(PLDMND, 1);
}

/* back to the FIFO path: the IDMAC off and reset */
static void dma_disarm(struct dw_mmc *h)
{
    h->write(BMOD, 0);
    h->write(CTRL, INT_ENABLE | RESET_DMA);
    wait_clear(h, CTRL, RESET_DMA, 100);
    h->write(h->dma64 ? IDINTEN64 : IDINTEN32, 0);
}

/* the data phase of a DMA transfer: one wait for DATA_DONE (or an error,
 * of the card's or the IDMAC's), then a read's data out of the buffer */
static int dma_wait(struct dw_mmc *h, unsigned char *buf, int bytes, int write)
{
    int idsts = h->dma64 ? IDSTS64 : IDSTS32;
    long start = h->ms(), budget = bytes / SD_SECTOR_SIZE * 500L + 1000;
    for (;;) {
        unsigned int event = h->read(EVENTS), ids = h->read(idsts);
        if (event & (DATA_ERR | LOCK_ERR)) return failed(h, "data error (IDMAC)", 0, bytes / 4);
        if (ids & IDS_ERRORS) return failed(h, "IDMAC error", 0, bytes / 4);
        /* DATA_DONE ends it: the JH7110's IDMAC moves the data but never
         * sets RI or TI (checked on the board against PIO reads) */
        if (event & DATA_DONE) break;
        if (h->ms() - start >= budget) return failed(h, "IDMAC transfer over its time budget", 0, bytes / 4);
        h->write(h->dma64 ? IDINTEN64 : IDINTEN32, IDS_AIS | IDS_FBE | IDS_DU | IDS_CES);
        pause(h, DATA_DONE | DATA_ERR | LOCK_ERR);
    }
    h->write(idsts, ~0U);
    if (!write) {
        h->dma_sync(h->dma_pa, bytes);
        copy(buf, h->dma_buf, bytes);
    }
    return 0;
}

/* A clean ILLEGAL_COMMAND permits a retry with single blocks. A bare
 * timeout, CRC error or failure after the data phase starts does not. */
static int transfer(struct dw_mmc *h, unsigned long lba, unsigned char *buf, int sectors, int write)
{
    if (wait_clear(h, STATUS, CARD_BUSY, 1000) < 0) return failed(h, "card busy for 1 s before a transfer", 0, 0);
    unsigned long address = h->high_capacity ? lba : lba * SD_SECTOR_SIZE;
    int bytes = sectors * SD_SECTOR_SIZE;
    int multi = sectors > 1;
    int dma = h->dma_ready && bytes <= h->dma_max;
    /* At 50 MHz the card can start the block after a CMD18's last before
     * the CMD12 that ends the read stops it: words of it stay in the FIFO
     * (seen on the board: a read began with 3 of them) and would come
     * first in this transfer. */
    if ((h->read(STATUS) >> 17) & 0x1fff) {
        h->write(CTRL, INT_ENABLE | RESET_FIFO);
        if (wait_clear(h, CTRL, RESET_FIFO, 100) < 0) return failed(h, "FIFO reset before a transfer", 0, 0);
    }
    h->write(BLKSIZE, SD_SECTOR_SIZE);
    h->write(BYTCNT, (unsigned int)bytes);
    if (dma) dma_arm(h, buf, bytes, write);
    unsigned int cmd = CMD_WAIT | CMD_DATA | RESP_R1;
    cmd |= write ? CMD_WRITE | (unsigned int)(24 + multi) : (unsigned int)(17 + multi);
    int rc = command(h, cmd, (unsigned int)address);
    unsigned int errors = rc == 0 ? h->read(RESP0) & R1_ERRORS : 0;
    int refused = multi && errors == R1_ILLEGAL;
    /* An SD card can leave an illegal command unanswered and report
     * it in the next R1. Ask before CMD12 can consume that status. */
    if (multi && rc == -2 && command(h, 13 | RESP_R1, h->rca) == 0)
        refused = (h->read(RESP0) & (R1_ERRORS | R1_STATE_READY)) == (R1_ILLEGAL | R1_TRAN_READY);
    if (rc == 0 && errors) failed(h, "R1 error status", 0, 0);
    if (rc == 0 && !errors && (dma ? dma_wait(h, buf, bytes, write) : fifo_io(h, buf, bytes, write)) == 0) {
        if (dma) dma_disarm(h);
        dma = 0;
        if (multi && r1(h, CMD_STOP | 12, 0) < 0) { failed(h, "CMD12 after the data failed", 0, 0); goto abort; }
        if ((!multi && !write) || card_ready(h) == 0) return 0;
    }

abort:
    if (dma) dma_disarm(h);
    /* Abort an incomplete data phase and discard any stale FIFO contents. */
    r1(h, CMD_STOP | 12, 0);
    h->write(CTRL, INT_ENABLE | RESET_FIFO);
    if (wait_clear(h, CTRL, RESET_FIFO, 100) < 0) return -1;
    h->write(EVENTS, ~0U);
    if (refused && card_ready(h) == 0) return -2;
    return -1;
}

int dw_mmc_transfer(struct dw_mmc *h, unsigned long lba, void *buf, int sectors, int write)
{
    if (sectors < 1 || sectors > 0x7fffffff / SD_SECTOR_SIZE ||
        lba >= h->sectors || (unsigned long)sectors > h->sectors - lba) return -1;
    unsigned long limit = h->high_capacity ? 0xffffffffUL : 0xffffffffUL / SD_SECTOR_SIZE;
    if (lba > limit || (unsigned long)(sectors - 1) > limit - lba) return -1;
    h->fail = 0;
    unsigned int direction = write ? 2 : 1;
    if (sectors == 1 || !(h->single_only & direction)) {
        int rc = transfer(h, lba, buf, sectors, write);
        if (rc == -1 && h->hs) {
            /* a failure in high speed: back to 25 MHz for good (the card
             * keeps working at a lower clock) and the transfer once more */
            h->hs = 0;
            h->slowed = 1;
            h->slow_fail = h->fail;
            h->slow_events = h->fail_events;
            h->slow_status = h->fail_status;
            h->slow_idsts = h->fail_idsts;
            h->slow_done = h->fail_done;
            h->slow_words = h->fail_words;
            h->slow_sectors = sectors;
            h->slow_write = write;
            if (set_clock(h, 25000000) < 0) return -1;
            rc = transfer(h, lba, buf, sectors, write);
        }
        if (rc != -2) return rc;
        h->single_only |= direction;
    }
    unsigned char *p = buf;
    for (int i = 0; i < sectors; i++, p += SD_SECTOR_SIZE)
        if (transfer(h, lba + i, p, 1, write) < 0) return -1;
    return 0;
}

int dw_mmc_flush(struct dw_mmc *h) { return card_ready(h); }

int dw_mmc_partition(struct dw_mmc *h, int part, unsigned long *first, unsigned long *count)
{
    unsigned char mbr[SD_SECTOR_SIZE];
    if (part < 1 || part > 4 || dw_mmc_transfer(h, 0, mbr, 1, 0) < 0 ||
        mbr[510] != 0x55 || mbr[511] != 0xaa) return -1;
    unsigned char *entry = mbr + 446 + 16 * (part - 1);
    int type = entry[4];
    unsigned long begin = get_le32(entry + 8), n = get_le32(entry + 12);
    if (!type || type == 5 || type == 0xf || type == 0x85 || type == 0xee ||
        !begin || begin >= h->sectors || !n || n > h->sectors - begin) return -1;
    *first = begin;
    *count = n;
    return 0;
}
