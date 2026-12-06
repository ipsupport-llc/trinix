/* DesignWare MSHC SD card protocol and FIFO transfers. The board layer
 * supplies MMIO and keeps the firmware's source clock, power and pinmux. */
#include "dwmmc.h"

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
#define CARDTHR    0x100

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
#define CMD_ERRORS (RESP_ERR | RESP_CRC | RESP_TO | LOCK_ERR)

/* Leave raw events latched for the request owner, including a data
 * completion that arrives before it has consumed CMD_DONE. */
int dw_mmc_irq(struct dw_mmc *h)
{
    if (!h->read(MASKED)) return 0;
    h->write(INTMASK, 0);
    return 1;
}

/* note why a transfer failed (the first reason only) and fail */
static int failed(struct dw_mmc *h, const char *why, int done, int words)
{
    if (!h->fail) {
        h->fail = why;
        h->fail_events = h->read(EVENTS);
        h->fail_status = h->read(STATUS);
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
    long div = (h->clock_hz + 2 * hz - 1) / (2 * hz);
    if (div < 1 || div > 255) return -1;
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
    if (set_clock(h, 25000000) < 0) return -1;
    h->write(CTRL, INT_ENABLE);      /* INTMASK gates the PLIC signal */
    h->sectors = sectors;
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

/* A clean ILLEGAL_COMMAND permits a retry with single blocks. A bare
 * timeout, CRC error or failure after the data phase starts does not. */
static int transfer(struct dw_mmc *h, unsigned long lba, unsigned char *buf, int sectors, int write)
{
    if (wait_clear(h, STATUS, CARD_BUSY, 1000) < 0) return failed(h, "card busy for 1 s before a transfer", 0, 0);
    unsigned long address = h->high_capacity ? lba : lba * SD_SECTOR_SIZE;
    int bytes = sectors * SD_SECTOR_SIZE;
    int multi = sectors > 1;
    h->write(BLKSIZE, SD_SECTOR_SIZE);
    h->write(BYTCNT, (unsigned int)bytes);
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
    if (rc == 0 && !errors && fifo_io(h, buf, bytes, write) == 0) {
        if (multi && r1(h, CMD_STOP | 12, 0) < 0) { failed(h, "CMD12 after the data failed", 0, 0); goto abort; }
        if ((!multi && !write) || card_ready(h) == 0) return 0;
    }

abort:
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
