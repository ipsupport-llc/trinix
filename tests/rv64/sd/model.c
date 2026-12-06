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

enum { STANDBY, TRANSFER, PROGRAMMING };
enum { OK, STUCK_RESET, STUCK_CMD, STALL_FIFO, SHORT_READ, DATA_CRC, EARLY_WRITE };

static struct {
    unsigned int reg[FIFO / 4], media[3][WORDS];
    int state, init_step, acmd, polls, legacy, width, failure;
    int direction, moved, queued, sector, aborted, busy_polls, status_polls;
    int clock_updates, command_seen;
    long now;
} m;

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
        assert(arg == RCA && m.state != STANDBY);
        if (m.state == PROGRAMMING && ++m.status_polls == 2) m.state = TRANSFER;
        *response = m.state == PROGRAMMING ? 0x0e00 : 0x0900;
        break;
    case 16:
        assert(m.legacy && m.init_step == 7 && arg == SD_SECTOR_SIZE);
        m.init_step++;
        break;
    case 6:
        assert(m.init_step == 7 + m.legacy && was_app && arg == 2);
        m.width = 4;
        break;
    case 17:
    case 24:
        assert(m.state == TRANSFER && (cmd & (1U << 9)));
        assert(!!(cmd & (1U << 10)) == (opcode == 24));
        assert(m.reg[0x1c / 4] == SD_SECTOR_SIZE && m.reg[0x20 / 4] == SD_SECTOR_SIZE);
        assert(m.clock_updates == 6 && m.reg[0x08 / 4] == 2);
        assert(m.reg[0x18 / 4] == (unsigned int)(m.width == 4));
        if (m.legacy) assert(arg % SD_SECTOR_SIZE == 0);
        m.sector = (int)(m.legacy ? arg / SD_SECTOR_SIZE : arg);
        assert(m.sector >= 0 && m.sector < 3);
        m.direction = opcode;
        m.moved = 0;
        m.queued = 0;
        break;
    case 12:
        assert(cmd & (1U << 14));
        m.direction = 0;
        m.aborted++;
        break;
    default:
        assert(0);
    }
}

static unsigned int model_read(int reg)
{
    assert(reg >= 0 && reg <= FIFO && reg % 4 == 0);
    if ((reg == 0x2c || reg == 0x44) && (m.reg[0x2c / 4] & START) && m.failure != STUCK_CMD)
        complete(m.reg[0x2c / 4]);
    if (reg == 0x44 && m.command_seen && m.direction) {
        if (m.failure == DATA_CRC) m.reg[reg / 4] |= 1U << 7;
        else if (m.failure == EARLY_WRITE) m.reg[reg / 4] |= DTO;
        else if (m.failure != STALL_FIFO && m.direction == 17 && !m.queued && m.moved < WORDS) {
            m.queued = 8;
            m.reg[reg / 4] |= 1U << 5;
            if (m.moved == WORDS - 8 || m.failure == SHORT_READ) m.reg[reg / 4] |= DTO;
        } else if (m.direction == 24 && m.failure != STALL_FIFO) {
            m.queued = m.queued > 8 ? m.queued - 8 : 0;
            if (!m.queued && m.moved == WORDS) {
                m.reg[reg / 4] |= DTO;
                m.direction = 0;
                m.state = PROGRAMMING;
                m.busy_polls = 3;
                m.status_polls = 0;
            }
        }
    }
    if (reg == 0x48) {
        unsigned int status = (unsigned int)m.queued << 17;
        if (m.busy_polls > 0) { m.busy_polls--; status |= 1U << 9; }
        if (m.direction == 24 && m.failure == STALL_FIFO) status = DEPTH << 17;
        return status;
    }
    if (reg == FIFO) {
        assert(m.direction == 17 && m.queued > 0 && m.moved < WORDS);
        m.queued--;
        if (m.moved + 1 == WORDS) m.direction = 0;
        return m.media[m.sector][m.moved++];
    }
    if (reg == 0x44 && (m.reg[reg / 4] & DONE)) m.command_seen = 1;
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
        assert(m.direction == 24 && m.queued < DEPTH && m.moved < WORDS);
        m.queued++;
        m.media[m.sector][m.moved++] = value;
        return;
    }
    if (reg == 0 && m.failure != STUCK_RESET) {
        m.queued = 0;
        value &= ~7U;
    }
    m.reg[reg / 4] = value;
    if (reg == 0x2c && (value & START)) m.command_seen = 0;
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

int main(void)
{
    unsigned char storage[SD_SECTOR_SIZE + 1];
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
        assert(dw_mmc_sector(&h, 2, buf, 1) == 0);
        assert(m.state == TRANSFER && m.busy_polls == 0 && m.status_polls == 2);
        assert(dw_mmc_flush(&h) == 0);
        memset(buf, 0, SD_SECTOR_SIZE);
        assert(dw_mmc_sector(&h, 2, buf, 0) == 0);
        for (int i = 0; i < SD_SECTOR_SIZE; i++) assert(buf[i] == (unsigned char)(17 * i));
        assert(dw_mmc_sector(&h, h.sectors, buf, 0) < 0);
    }

    for (int failure = STALL_FIFO; failure <= EARLY_WRITE; failure++) {
        m.failure = failure;
        long start = m.now;
        assert(dw_mmc_sector(&h, 2, buf, failure == EARLY_WRITE) < 0);
        assert(m.aborted == failure - STALL_FIFO + 1 && m.queued == 0);
        assert(m.now - start < 1100);
        m.failure = OK;
        assert(dw_mmc_sector(&h, 2, buf, 0) == 0);
    }

    unsigned long off, count;
    unsigned char *mbr = (unsigned char *)m.media[0];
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
    puts("ok   rv64sd: SDHC and SDSC init, FIFO read/write, busy, errors and MBR bounds");
    return 0;
}
