/* Model the command latch, card states, finite FIFO and W1C events. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "dwmmc.h"

#define FIFO 0x200
#define DEPTH 32
#define WORDS (SD_SECTOR_SIZE / 4)
#define START (1U << 31)
#define DONE 4U
#define DTO 8U
#define RCA 0x12340000U
#define NSECTORS 10
#define BLOCK_SECTORS 8
#define TX_READY (1U << 4)
#define RX_READY (1U << 5)

enum { STANDBY, TRANSFER, PROGRAMMING, STREAMING };
enum { OK, STUCK_RESET, STUCK_CMD, STALL_FIFO, SHORT_READ, DATA_CRC, EARLY_WRITE,
       REFUSE_MULTI, REFUSE_SILENT, NO_RESPONSE, BAD_R1, STUCK_BUSY, NO_IRQ, DEEP_FIFO,
       LEFTOVER };                  /* LEFTOVER: CMD12 comes after words of the next block reached the FIFO */

static struct {
    unsigned int reg[FIFO / 4], media[NSECTORS * WORDS];
    int state, init_step, acmd, polls, legacy, width, failure;
    int direction, moved, queued, sector, stops, busy_polls, status_polls;
    int clock_updates, words, multi_write, programming_waits;
    int irq_mode, sleeps, irqs, busy_sleeps, peer_steps;
    int commands[64];
    unsigned int status_error;
    unsigned int switch_status[16]; /* CMD6's 64 bytes */
    int hs, from_status, stale, switches;
    long now;
} m;
static struct dw_mmc *irq_host;

static long model_ms(void) { return ++m.now; }

static void complete(unsigned int cmd)
{
    unsigned int arg = m.reg[0x28 / 4], *response = &m.reg[0x30 / 4];
    int opcode = cmd & 63;
    m.reg[0x2c / 4] &= ~START;
    if (cmd & (1U << 21)) {
        assert(opcode == 0);
        m.clock_updates++;
        return;
    }

    m.reg[0x44 / 4] |= DONE;
    m.commands[opcode]++;
    int was_app = m.acmd;
    m.acmd = 0;
    *response = 0;
    switch (opcode) {
    case 0:
        assert(m.init_step == 0 && (cmd & (1U << 15)));
        assert(m.reg[0x08 / 4] == 125 && m.reg[0x10 / 4] == 1);
        assert(m.reg[0x18 / 4] == 0 && m.clock_updates == 3);
        assert(m.reg[0x80 / 4] == 0 && m.reg[0x24 / 4] == 0);
        m.init_step = 1;
        break;
    case 8:
        assert(m.init_step == 1 && arg == 0x1aa);
        m.init_step = 2;
        if (m.legacy) m.reg[0x44 / 4] |= 1U << 8;
        else *response = arg;
        break;
    case 55:
        assert(arg == (m.init_step < 5 ? 0 : RCA));
        *response = 1U << 5;
        m.acmd = 1;
        break;
    case 41:
        assert(m.init_step == 2 && was_app);
        assert(arg == (m.legacy ? 0x00ff8000U : 0x40ff8000U));
        *response = 0x00ff8000U;
        if (++m.polls == 3) {
            *response |= m.legacy ? 0x80000000U : 0xc0000000U;
            m.init_step = 3;
        }
        break;
    case 2:
        assert(m.init_step == 3 && (cmd & (1U << 7)) && arg == 0);
        m.init_step++;
        break;
    case 3:
        assert(m.init_step == 4 && arg == 0);
        *response = RCA;
        m.state = STANDBY;
        m.init_step++;
        break;
    case 9:
        assert(m.init_step == 5 && (cmd & (1U << 7)) && arg == RCA);
        if (m.legacy) {
            /* CSD v1: READ_BL_LEN=9, C_SIZE=255, C_SIZE_MULT=0. */
            m.reg[0x38 / 4] = (9U << 16) | 63U;
            m.reg[0x34 / 4] = 3U << 30;
        } else {
            /* CSD v2: C_SIZE=7. */
            m.reg[0x3c / 4] = 1U << 30;
            m.reg[0x34 / 4] = 7U << 16;
        }
        m.init_step++;
        break;
    case 7:
        assert(m.init_step == 6 && m.state == STANDBY && arg == RCA);
        m.state = TRANSFER;
        m.init_step++;
        break;
    case 13:
        assert(arg == RCA && m.state != STANDBY && m.state != STREAMING && !m.busy_polls);
        if (m.state == PROGRAMMING && ++m.status_polls == 2) m.state = TRANSFER;
        *response = (m.state == PROGRAMMING ? 0x0e00 : 0x0900) | m.status_error;
        m.status_error = 0;
        break;
    case 16:
        assert(m.legacy && m.init_step == 7 && arg == SD_SECTOR_SIZE);
        m.init_step++;
        break;
    case 6:
        if (was_app) {              /* ACMD6: the bus width */
            assert(m.init_step == 7 + m.legacy && arg == 2);
            m.width = 4;
            break;
        }
        /* CMD6: check (mode 0) or switch (mode 1) group 1 to high speed */
        assert(m.state == TRANSFER && m.width == 4 && (cmd & (1U << 9)) && !(cmd & (1U << 10)));
        assert(m.reg[0x1c / 4] == 64 && m.reg[0x20 / 4] == 64);
        assert(arg == (m.switches ? 0x80fffff1U : 0x00fffff1U));
        memset(m.switch_status, 0, sizeof m.switch_status);
        m.switch_status[3] = m.hs ? 3U << 8 : 1U << 8;     /* byte 13: functions 0 (and 1) */
        m.switch_status[4] = m.hs ? 1U : 0xfU;            /* byte 16: function 1, or 0xf: no */
        m.switches++;
        m.from_status = 1;
        m.words = 16;
        m.moved = m.queued = 0;
        m.direction = 17;
        break;
    case 17:
    case 18:
    case 24:
    case 25: {
        int write = opcode >= 24, multi = opcode == 18 || opcode == 25;
        assert(m.state == TRANSFER && (cmd & (1U << 9)));
        assert(!!(cmd & (1U << 10)) == write);
        assert(m.reg[0x1c / 4] == SD_SECTOR_SIZE);
        assert(m.reg[0x20 / 4] == (unsigned int)(multi ? BLOCK_SECTORS : 1) * SD_SECTOR_SIZE);
        if (multi && (m.failure == REFUSE_MULTI || m.failure == BAD_R1)) {
            *response = m.failure == REFUSE_MULTI ? 1U << 22 : 1U << 31;
            break;
        }
        if (multi && (m.failure == REFUSE_SILENT || m.failure == NO_RESPONSE)) {
            m.reg[0x44 / 4] |= 1U << 8;
            if (m.failure == REFUSE_SILENT) m.status_error = 1U << 22;
            break;
        }
        assert(m.clock_updates == 6 && m.reg[0x08 / 4] == 2);
        assert(m.reg[0x18 / 4] == (unsigned int)(m.width == 4));
        if (m.legacy) assert(arg % SD_SECTOR_SIZE == 0);
        m.sector = (int)(m.legacy ? arg / SD_SECTOR_SIZE : arg);
        assert(m.sector >= 0 && m.sector + (multi ? BLOCK_SECTORS : 1) <= NSECTORS);
        m.words = (int)(m.reg[0x20 / 4] / 4);
        m.direction = write ? 24 : 17;
        m.from_status = 0;
        if (multi) {
            m.state = STREAMING;
            m.multi_write = write;
        }
        m.moved = 0;
        m.queued = 0;
        break;
    }
    case 12:
        assert(cmd & (1U << 14));
        m.direction = 0;
        m.stops++;
        if (m.state == STREAMING && !m.multi_write && m.failure == LEFTOVER) m.stale = 3;
        if (m.state == STREAMING) {
            m.state = m.multi_write ? PROGRAMMING : TRANSFER;
            if (m.multi_write) {
                m.busy_polls = 3;
                m.status_polls = 0;
                m.programming_waits++;
            }
        }
        break;
    default:
        assert(0);
    }
}

static void advance(void)
{
    if (m.busy_polls && m.failure != STUCK_BUSY) m.busy_polls--;
    if (m.reg[0x2c / 4] & START) {
        if (m.failure == STUCK_CMD) return;
        complete(m.reg[0x2c / 4]);
        return;
    }
    unsigned int *events = &m.reg[0x44 / 4];
    if (m.direction) {
        if (m.failure == DATA_CRC) *events |= 1U << 7;
        else if (m.failure == EARLY_WRITE) *events |= DTO;
        else if (m.failure != STALL_FIFO && m.direction == 17 && !m.queued && m.moved < m.words) {
            /* DEEP_FIFO: a FIFO deeper than the device tree's fifo-depth,
             * filled past it while the request slept (the JH7110's) */
            m.queued = m.failure == DEEP_FIFO ? (m.words - m.moved < DEPTH + 8 ? m.words - m.moved : DEPTH + 8) : 8;
            *events |= RX_READY;
            if (m.moved + m.queued == m.words || m.failure == SHORT_READ) *events |= DTO;
        } else if (m.direction == 24 && m.failure != STALL_FIFO) {
            m.queued = m.queued > 8 ? m.queued - 8 : 0;
            if (m.queued <= DEPTH / 2) *events |= TX_READY;
            if (!m.queued && m.moved == m.words) {
                *events |= DTO;
                m.direction = 0;
                if (m.state != STREAMING) {
                    m.state = PROGRAMMING;
                    m.busy_polls = 3;
                    m.status_polls = 0;
                    m.programming_waits++;
                }
            }
        }
    }
}

static unsigned int model_read(int reg)
{
    assert(reg >= 0 && reg <= FIFO && reg % 4 == 0);
    if (!m.irq_mode && (reg == 0x2c || reg == 0x44 || reg == 0x48)) advance();
    if (reg == 0x40) return m.reg[0x44 / 4] & m.reg[0x24 / 4];
    if (reg == 0x48) {
        unsigned int status = (unsigned int)(m.queued + m.stale) << 17;
        if (m.busy_polls > 0) status |= 1U << 9;
        if (m.direction == 24 && m.failure == STALL_FIFO) status = DEPTH << 17;
        return status;
    }
    if (reg == FIFO) {
        if (m.stale) {              /* the next block's words, never asked for */
            m.stale--;
            return 0xdeadbeefU;
        }
        assert(m.direction == 17 && m.queued > 0 && m.moved < m.words);
        m.queued--;
        if (m.moved + 1 == m.words) m.direction = 0;
        if (m.from_status) return m.switch_status[m.moved++];
        return m.media[m.sector * WORDS + m.moved++];
    }
    return m.reg[reg / 4];
}

static void model_write(int reg, unsigned int value)
{
    assert(reg >= 0 && reg <= FIFO && reg % 4 == 0);
    if (reg == 0x44) {
        m.reg[reg / 4] &= ~value;
        return;
    }
    if (reg == FIFO) {
        assert(m.direction == 24 && m.queued < DEPTH && m.moved < m.words);
        m.queued++;
        m.media[m.sector * WORDS + m.moved++] = value;
        return;
    }
    if (reg == 0 && m.failure != STUCK_RESET) {
        if (value & 2) m.stale = 0;     /* the FIFO reset */
        m.queued = 0;
        value &= ~7U;
    }
    m.reg[reg / 4] = value;
}

static void model_pause(unsigned int mask)
{
    assert(mask == m.reg[0x24 / 4]);
    m.sleeps++;
    m.peer_steps++;                 /* work that can run only while the CPU sleeps */
    if (m.busy_polls) m.busy_sleeps++;
    advance();
    if (m.failure != NO_IRQ && dw_mmc_irq(irq_host)) {
        m.irqs++;
        assert(m.reg[0x24 / 4] == 0);
    }
}

static struct dw_mmc setup(int legacy, int failure)
{
    memset(&m, 0, sizeof(m));
    m.reg[0x6c / 4] = 0x280a;
    m.reg[0x70 / 4] = 1U << 7;
    m.legacy = legacy;
    m.failure = failure;
    m.width = 1;
    struct dw_mmc h = {
        .read = model_read, .write = model_write, .ms = model_ms,
        .clock_hz = 100000000, .fifo_depth = DEPTH, .wide = !legacy
    };
    return h;
}

static void block_io(int legacy, int irq)
{
    unsigned char storage[BLOCK_SECTORS * SD_SECTOR_SIZE + 1];
    unsigned char *buf = storage + 1;
    int bytes = (int)sizeof(storage) - 1;
    struct dw_mmc h = setup(legacy, OK);
    assert(dw_mmc_init(&h) == 0);
    if (irq) {
        irq_host = &h;
        h.pause = model_pause;
        m.irq_mode = 1;
    }
    for (int i = 0; i < bytes; i++) buf[i] = (unsigned char)(17 * i + i / SD_SECTOR_SIZE);
    assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 1) == 0);
    assert(m.commands[25] == 1 && m.commands[24] == 0 && m.stops == 1);
    assert(m.state == TRANSFER && m.programming_waits == 1 && m.commands[13] == 3);
    memset(buf, 0, bytes);
    assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 0) == 0);
    assert(m.commands[18] == 1 && m.commands[17] == 0 && m.stops == 2);
    for (int i = 0; i < bytes; i++) assert(buf[i] == (unsigned char)(17 * i + i / SD_SECTOR_SIZE));
    assert(dw_mmc_transfer(&h, h.sectors - 1, buf, BLOCK_SECTORS, 0) < 0);
    assert(dw_mmc_transfer(&h, 2, buf, 0, 0) < 0);
    if (irq) {
        assert(m.irqs > 10 && m.sleeps >= m.irqs && m.peer_steps == m.sleeps && m.busy_sleeps >= 3);
        m.failure = NO_IRQ;
        int irqs = m.irqs;
        assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 0) == 0 && m.irqs == irqs);
        m.failure = DEEP_FIFO;
        memset(buf, 0, bytes);
        assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 0) == 0);
        for (int i = 0; i < bytes; i++) assert(buf[i] == (unsigned char)(17 * i + i / SD_SECTOR_SIZE));
    }
}

static void async_errors(void)
{
    unsigned char buf[BLOCK_SECTORS * SD_SECTOR_SIZE] = {0};
    const int failures[] = { STALL_FIFO, DATA_CRC, STUCK_CMD, BAD_R1, STUCK_BUSY,
                             NO_RESPONSE, REFUSE_MULTI, REFUSE_SILENT };
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); i++) {
        struct dw_mmc h = setup(0, OK);
        assert(dw_mmc_init(&h) == 0);
        irq_host = &h;
        h.pause = model_pause;
        m.irq_mode = 1;
        m.failure = failures[i];
        long start = m.now;
        int rc = dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 1);
        if (m.failure == REFUSE_MULTI || m.failure == REFUSE_SILENT) {
            assert(rc == 0 && m.commands[25] == 1 && m.commands[24] == BLOCK_SECTORS);
            assert(m.programming_waits == BLOCK_SECTORS);
            m.failure = OK;
            assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 1) == 0);
            assert(m.commands[25] == 1 && m.commands[24] == 2 * BLOCK_SECTORS);
            assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 0) == 0);
            assert(m.commands[18] == 1 && m.commands[17] == 0);
        } else {
            assert(rc < 0 && m.now - start < 1500 && !m.commands[24] && !h.single_only);
        }
        assert(m.reg[0x24 / 4] == 0);
    }
}

/* SD high speed: the switch with CMD6 at init (the clock stays at 25 MHz
 * until an IDMAC runs, which the model has not); a card without it stays
 * in default speed; words left in the FIFO after a multi-block read's
 * CMD12 are dropped before the next transfer. */
static void high_speed(void)
{
    unsigned char buf[BLOCK_SECTORS * SD_SECTOR_SIZE];
    for (int hs = 0; hs <= 1; hs++) {
        struct dw_mmc h = setup(0, OK);
        m.hs = hs;
        h.high_speed = 1;
        assert(dw_mmc_init(&h) == 0);
        assert(h.hs_card == hs && !h.hs && m.switches == 1 + hs && m.commands[6] == 2 + hs);
        assert(m.reg[0x08 / 4] == 2);
        for (int i = 0; i < (int)sizeof buf; i++) buf[i] = (unsigned char)(31 * i + 7);
        assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 1) == 0);
        m.failure = LEFTOVER;
        for (int pass = 0; pass < 2; pass++) {
            memset(buf, 0, sizeof buf);
            assert(dw_mmc_transfer(&h, 2, buf, BLOCK_SECTORS, 0) == 0 && m.stale == 3);
            for (int i = 0; i < (int)sizeof buf; i++) assert(buf[i] == (unsigned char)(31 * i + 7));
        }
    }
    struct dw_mmc h = setup(1, OK);         /* a 1-bit bus: no high speed asked */
    m.hs = 1;
    h.high_speed = 1;
    assert(dw_mmc_init(&h) == 0 && !h.hs_card && m.switches == 0);
}

int main(void)
{
    unsigned char storage[BLOCK_SECTORS * SD_SECTOR_SIZE + 1];
    unsigned char *buf = storage + 1;       /* exercise unaligned buffers */
    struct dw_mmc h = setup(0, STUCK_RESET);
    assert(dw_mmc_init(&h) < 0 && m.now < 200);
    h = setup(0, STUCK_CMD);
    assert(dw_mmc_init(&h) < 0 && m.now < 200);

    for (int legacy = 0; legacy <= 1; legacy++) {
        h = setup(legacy, OK);
        assert(dw_mmc_init(&h) == 0);
        assert(h.sectors == (legacy ? 1024UL : 8192UL));
        for (int i = 0; i < SD_SECTOR_SIZE; i++) buf[i] = (unsigned char)(17 * i);
        assert(dw_mmc_transfer(&h, 2, buf, 1, 1) == 0);
        assert(m.state == TRANSFER && m.busy_polls == 0 && m.status_polls == 2);
        assert(dw_mmc_flush(&h) == 0);
        memset(buf, 0, SD_SECTOR_SIZE);
        assert(dw_mmc_transfer(&h, 2, buf, 1, 0) == 0);
        for (int i = 0; i < SD_SECTOR_SIZE; i++) assert(buf[i] == (unsigned char)(17 * i));
        assert(dw_mmc_transfer(&h, h.sectors, buf, 1, 0) < 0);
    }

    int stops = m.stops;
    for (int failure = STALL_FIFO; failure <= EARLY_WRITE; failure++) {
        m.failure = failure;
        long start = m.now;
        assert(dw_mmc_transfer(&h, 2, buf, 1, failure == EARLY_WRITE) < 0);
        assert(m.stops == ++stops && m.queued == 0);
        assert(m.now - start < 1100);
        m.failure = OK;
        assert(dw_mmc_transfer(&h, 2, buf, 1, 0) == 0);
    }

    unsigned long off, count;
    unsigned char *mbr = (unsigned char *)m.media;
    unsigned char *entry = mbr + 462;
    assert(dw_mmc_partition(&h, 2, &off, &count) < 0);
    mbr[510] = 0x55;
    mbr[511] = 0xaa;
    entry[4] = 0x83;
    entry[8] = 2;
    entry[13] = 2;
    assert(dw_mmc_partition(&h, 2, &off, &count) == 0 && off == 2 && count == 512);
    assert(dw_mmc_partition(&h, 1, &off, &count) < 0);
    assert(dw_mmc_partition(&h, 5, &off, &count) < 0);
    entry[13] = 4;
    assert(dw_mmc_partition(&h, 2, &off, &count) < 0);
    entry[4] = 0xee;
    assert(dw_mmc_partition(&h, 2, &off, &count) < 0);
    block_io(0, 0);
    block_io(1, 0);
    block_io(0, 1);
    async_errors();
    high_speed();
    puts("ok   rv64sd: SDHC/SDSC, MBR bounds, CMD18/CMD25 + CMD12, IRQ/FIFO, busy, errors and refusal");
    puts("     rv64sd: high speed switched with CMD6 (50 MHz with the IDMAC), stale FIFO words dropped before a transfer");
    puts("     rv64sd: eight-sector write uses 1 data command, 1 stop and 1 programming wait (singles: 8 data commands and 8 waits)");
    return 0;
}
