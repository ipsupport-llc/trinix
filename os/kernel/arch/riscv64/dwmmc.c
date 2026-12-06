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
#define FIFO_IRQS  (3U << 4)
#define RESP_CRC   (1U << 6)
#define RESP_TO    (1U << 8)
#define LOCK_ERR   (1U << 12)
#define DATA_ERR   ((1U << 7) | (31U << 9) | (1U << 15))
#define CARD_BUSY  (1U << 9)
#define R1_ERRORS  0xfff9a008U
#define SD_OCR     0x00ff8000U
#define SD_CCS     (1U << 30)
#define SD_READY   (1U << 31)
#define RESET_ALL  7U
#define RESET_FIFO 2U

static int wait_clear(struct dw_mmc *h, int reg, unsigned int mask, long ms)
{
    long start = h->ms();
    do {
        if (!(h->read(reg) & mask)) return 0;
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
    if (wait_clear(h, CMD, CMD_START, 100) < 0) return -1;
    h->write(EVENTS, ~0U);
    h->write(CMDARG, arg);
    h->write(CMD, cmd | CMD_START | CMD_HOLD);
    long start = h->ms();
    do {
        unsigned int event = h->read(EVENTS);
        if (event & (RESP_ERR | RESP_CRC | LOCK_ERR)) return -1;
        if (event & RESP_TO) return -2;
        if (event & CMD_DONE) return 0;
    } while (h->ms() - start < 150);
    return -1;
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
    if (wait_clear(h, STATUS, CARD_BUSY, 1000) < 0) return -1;
    long start = h->ms();
    do {
        if (r1(h, 13, h->rca) < 0) return -1;
        if ((h->read(RESP0) & 0x1f00) == 0x0900) return 0;  /* TRAN, ready */
    } while (h->ms() - start < 1000);
    return -1;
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

static int fifo_io(struct dw_mmc *h, unsigned char *buf, int write)
{
    int done = 0, words = SD_SECTOR_SIZE / 4;
    long start = h->ms();
    do {
        unsigned int event = h->read(EVENTS);
        if ((event & DATA_ERR) || (write && (event & DATA_DONE) && done != words)) return -1;
        /* On reads DATA_DONE can arrive with the final words still queued. */
        int count = (int)((h->read(STATUS) >> 17) & 0x1fff);
        if (count > h->fifo_depth) return -1;
        int n = write ? h->fifo_depth - count : count;
        if (n > words - done) n = words - done;
        for (int i = 0; i < n; i++, done++) {
            unsigned char *p = buf + 4 * done;
            if (write) h->write(h->fifo, get_le32(p));
            else put_le32(p, h->read(h->fifo));
        }
        if (event & FIFO_IRQS) h->write(EVENTS, event & FIFO_IRQS);
        if (event & DATA_DONE)
            return done == words && !(h->read(EVENTS) & DATA_ERR) ? 0 : -1;
    } while (h->ms() - start < 1000);
    return -1;
}

int dw_mmc_sector(struct dw_mmc *h, unsigned long lba, void *buf, int write)
{
    if (lba >= h->sectors || wait_clear(h, STATUS, CARD_BUSY, 1000) < 0) return -1;
    unsigned long address = h->high_capacity ? lba : lba * SD_SECTOR_SIZE;
    if (address > 0xffffffffUL) return -1;
    h->write(BLKSIZE, SD_SECTOR_SIZE);
    h->write(BYTCNT, SD_SECTOR_SIZE);
    unsigned int cmd = CMD_WAIT | CMD_DATA | (write ? CMD_WRITE | 24 : 17);
    if (r1(h, cmd, (unsigned int)address) == 0 && fifo_io(h, buf, write) == 0 &&
        (!write || card_ready(h) == 0)) return 0;

    /* Abort an incomplete data phase and discard any stale FIFO contents. */
    r1(h, CMD_STOP | 12, 0);
    h->write(CTRL, RESET_FIFO);
    wait_clear(h, CTRL, RESET_FIFO, 100);
    h->write(EVENTS, ~0U);
    return -1;
}

int dw_mmc_flush(struct dw_mmc *h) { return card_ready(h); }

int dw_mmc_partition(struct dw_mmc *h, int part, unsigned long *first, unsigned long *count)
{
    unsigned char mbr[SD_SECTOR_SIZE];
    if (part < 1 || part > 4 || dw_mmc_sector(h, 0, mbr, 0) < 0 ||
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
