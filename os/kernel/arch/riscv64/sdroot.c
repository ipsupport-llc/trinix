/* Use SDIO1's primary MBR partition as the kernel's single TFS disk. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "dwmmc.h"

#define SECTORS_PER_BLOCK (BSIZE / SD_SECTOR_SIZE)
static struct dw_mmc sd;
static unsigned long first;
static long blocks;

static long sd_reg(int reg)
{
    long addr = rv_hw.mmc + reg;
    return rv_board_mapped ? rv_device_va(RV_MMC_SLOT, addr) : addr;
}

static unsigned int sd_read(int reg) { return rv_mmio_read(sd_reg(reg)); }
static void sd_write(int reg, unsigned int val) { rv_mmio_write(sd_reg(reg), val); }

static int sep(char c) { return c == ' ' || c == '\t'; }

static int prefix(const char *s, const char *want)
{
    while (*want && *s == *want) { s++; want++; }
    return !*want;
}

static int root_partition(const char *args)
{
    const char *value = 0;
    long len = 0;
    for (const char *p = args; *p;) {
        while (sep(*p)) p++;
        const char *begin = p;
        while (*p && !sep(*p)) p++;
        if (p - begin >= 5 && prefix(begin, "root=")) {
            value = begin + 5;
            len = p - value;
        }
    }
    if (!value || (len == 7 && prefix(value, "ramdisk"))) return 0;
    if (len == 9 && prefix(value, "mmcblk1p") && value[8] >= '1' && value[8] <= '4')
        return value[8] - '0';
    panic("expected root=ramdisk or root=mmcblk1p1 through mmcblk1p4");
    return 0;
}

long rv_sd_root(const char *args)
{
    int part = root_partition(args);
    if (!part) return 0;
    if (!rv_hw.mmc) panic("SD root requested but SDIO1 is absent from the FDT");
    if (rv_hw.mmc_clock <= 0 || rv_hw.mmc_clock > 204000000)
        panic("SD root: invalid CIU clock");
    sd.read = sd_read;
    sd.write = sd_write;
    sd.ms = arch_clock_ms;
    sd.clock_hz = rv_hw.mmc_clock;
    sd.wide = rv_hw.mmc_wide;
    sd.fifo_depth = rv_hw.mmc_fifo;
    if (dw_mmc_init(&sd) < 0) panic("SD root: card initialization failed");
    unsigned long count;
    if (dw_mmc_partition(&sd, part, &first, &count) < 0 || count < SECTORS_PER_BLOCK)
        panic("SD root: invalid MBR partition");
    blocks = (long)(count / SECTORS_PER_BLOCK);
    kprintf("  root disk: mmcblk1p%d, %ld TFS blocks (%d-bit PIO)\n",
            part, blocks, sd.wide ? 4 : 1);
    return blocks;
}

long rv_sd_blocks(void) { return blocks; }

long rv_sd_io(long op, long block, void *buf)
{
    if (block < 0 || block >= blocks || (op != DISK_READ && op != DISK_WRITE)) return -1;
    unsigned long lba = first + (unsigned long)block * SECTORS_PER_BLOCK;
    unsigned char *p = buf;
    for (int i = 0; i < SECTORS_PER_BLOCK; i++)
        if (dw_mmc_sector(&sd, lba + i, p + i * SD_SECTOR_SIZE, op == DISK_WRITE) < 0)
            return -1;
    return 0;
}

long rv_sd_flush(void) { return dw_mmc_flush(&sd) == 0 ? 0 : -2; }
#endif
