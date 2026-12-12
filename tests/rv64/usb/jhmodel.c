/* Host-side model of the JH7110 PCIe controller. It parses the generated
 * FDT with the kernel's real parser, then runs the real host initialization
 * against a sparse register file. The first run has no data-link bit and
 * must finish as the one clean no-link diagnostic; the second links up. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NCPU 8
#include "../../../os/kernel/arch/riscv64/board.h"

int rv_fdt_read(const void *dtb, long hart, long image);
#define ENODEV 19

/* The kernel objects supply the interfaces; these host definitions satisfy
 * their machine-dependent calls. */
struct rv_board_info rv_hw;
static char logbuf[32768];
static size_t loglen;
static long now;

void mem_reserve(long base, long size) { (void)base; (void)size; }

void kprintf(char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(logbuf + loglen, sizeof logbuf - loglen, fmt, ap);
    va_end(ap);
    assert(n > 0 && loglen + (size_t)n < sizeof logbuf);
    loglen += (size_t)n;
}

long arch_clock_ms(void) { return ++now; }

#define NSLOTS 24
static unsigned long slot_phys[NSLOTS];
static const unsigned long slot_virt0 = 0x100000000UL;
#define MEGA 0x200000UL

long rv_io_map(int slot, long pa, long size)
{
    assert(slot >= 0 && slot < NSLOTS && pa > 0 && size > 0);
    unsigned long first = (unsigned long)pa / MEGA;
    assert((unsigned long)pa + (unsigned long)size - 1 < (first + 1) * MEGA);
    slot_phys[slot] = first * MEGA;
    return (long)(slot_virt0 + (unsigned long)slot * MEGA + ((unsigned long)pa % MEGA));
}

/* the dynamic slots (pcie1's registers): the slot that maps pa's
 * megapage already, else the next free one from 19 */
long rv_io_va(long pa)
{
    unsigned long first = (unsigned long)pa / MEGA;
    for (int slot = 0; slot < NSLOTS; slot++)
        if (slot_phys[slot] == first * MEGA) return (long)(slot_virt0 + (unsigned long)slot * MEGA + ((unsigned long)pa % MEGA));
    for (int slot = 19; slot < 32 && slot < NSLOTS; slot++)
        if (!slot_phys[slot]) return rv_io_map(slot, pa, 1);
    return 0;
}

struct cell { unsigned long addr, value; };
static struct cell cells[8192];
static int ncells;

static unsigned long phys_of(long va)
{
    unsigned long x = (unsigned long)va;
    assert(x >= slot_virt0);
    unsigned long rel = x - slot_virt0;
    int slot = (int)(rel / MEGA);
    assert(slot >= 0 && slot < NSLOTS && slot_phys[slot]);
    return slot_phys[slot] + rel % MEGA;
}

static struct cell *cell_at(unsigned long addr, int create)
{
    for (int i = 0; i < ncells; i++)
        if (cells[i].addr == addr) return &cells[i];
    if (!create) return 0;
    assert(ncells < (int)(sizeof cells / sizeof cells[0]));
    cells[ncells].addr = addr;
    cells[ncells].value = 0;
    return &cells[ncells++];
}

static void model_write(unsigned long pa, unsigned int value)
{
    cell_at(pa, 1)->value = value;
    /* In the reset controller a zero bit in the assert register becomes a
     * one in the not-in-reset status word. */
    if (pa == 0x10230074UL) {
        struct cell *status = cell_at(0x10230078UL, 1);
        status->value = ~value;
    }
}

unsigned int rv_mmio_read(long va)
{
    struct cell *c = cell_at(phys_of(va), 0);
    return c ? (unsigned int)c->value : 0;
}

void rv_mmio_write(long va, unsigned int value) { model_write(phys_of(va), value); }

static unsigned int reg(unsigned long pa)
{
    struct cell *c = cell_at(pa, 0);
    return c ? (unsigned int)c->value : 0;
}

static void reset_model(void)
{
    ncells = 0;
    memset(slot_phys, 0, sizeof slot_phys);
    loglen = 0;
    logbuf[0] = 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    static unsigned char dtb[8192];
    size_t n = fread(dtb, 1, sizeof dtb, f);
    assert(n > 100 && n < sizeof dtb && fclose(f) == 0);

    /* The final validation compares the host buffer's address with RAM and
     * fails on a host. Parsing itself has already happened by then. */
    rv_fdt_read(dtb, 1, 0);
    assert(rv_hw.jh7110);
    assert(rv_hw.pc.pcie_domain == 0);
    assert(rv_hw.pc.pcie_cfg == 0x940000000L && rv_hw.pc.pcie_cfg_size == 0x01000000L);
    assert(rv_hw.pc.pcie_apb == 0x2b000000L);
    assert(rv_hw.pc.pci_mem32 == 0x30000000L && rv_hw.pc.pci_mem32_size == 0x08000000L);
    assert(rv_hw.pc.pci_mem64 == 0x900000000L && rv_hw.pc.pci_mem64_size == 0x40000000L);
    assert(rv_hw.pc.pci_mem32_pci == 0x30000000L && rv_hw.pc.pci_mem64_pci == 0x900000000L);
    assert(rv_hw.pc.pcie_stgcrg == 0x10230000L && rv_hw.pc.pcie_stgcon == 0x10240000L);
    assert(rv_hw.pc.pcie_syscon == 0x13030000L && rv_hw.pc.pcie_gpio == 0x13040000L);
    assert(rv_hw.pc.pcie_phy == 0x10210000L);
    assert(rv_hw.pc.pcie_ar == 0xc0 && rv_hw.pc.pcie_aw == 0xc4);
    assert(rv_hw.pc.pcie_rp_nep == 0x130 && rv_hw.pc.pcie_lnksta == 0x1b8);
    assert(rv_hw.pc.pcie_perst == 26 && rv_hw.pc.pcie_perst_low);
    assert(rv_hw.pc.pcie_power == 32 && !rv_hw.pc.pcie_power_low);
    assert(rv_hw.pc.pcie_noc_clock && rv_hw.pc.pcie_stgclks == ((1U << 8) | (1U << 9) | (1U << 10)));
    assert((rv_hw.pc.pcie_stgresets & 0x0001f800U) == 0x0001f800U);
    assert(rv_hw.pc.pcie_phy_mode == 0x148 && rv_hw.pc.pcie_phy_usb == 0x1f4);
    assert(rv_hw.pc.pcie_phy_connect == 0x18);

    int rc = rv_jh7110_pcie_start();
    assert(rc == -ENODEV);
    assert(strstr(logbuf, "pcie0: no link after") != 0);
    assert(strstr(logbuf, "lnksta 0") != 0);
    assert(!strstr(logbuf, "link up"));

    /* Clocks and reset status: NOC 96, slave-main 14 and PCIe0 8..10. */
    assert(reg(0x13020000UL + 4 * 96) & 0x80000000U);
    assert(reg(0x10230000UL + 4 * 14) & 0x80000000U);
    assert(reg(0x10230000UL + 4 * 8) & 0x80000000U);
    assert(reg(0x10230000UL + 4 * 9) & 0x80000000U);
    assert(reg(0x10230000UL + 4 * 10) & 0x80000000U);
    assert((reg(0x10230078UL) & 0x0001f800U) == 0x0001f800U);

    /* Root-port setup, the PHY mux and the first three outbound windows. */
    assert(reg(0x2b000080UL) & 1);
    assert((reg(0x2b0000fcUL) & 8) != 0);
    assert((reg(0x2b0003f0UL) & 4) == 0);
    assert(reg(0x10210028UL) == 0x91 && reg(0x10210080UL) == 0x0c);
    assert((reg(0x10240148UL) & (3U << 20)) == 0);
    assert((reg(0x102401f4UL) & (3U << 2)) == (1U << 3));
    assert((reg(0x1021017cUL) & (1U << 4)) == 0);
    unsigned long atr = 0x2b000800UL;
    assert(reg(atr + 0x10) == 1);
    assert((reg(atr) & 1) != 0);
    assert((reg(atr) & 0xfffff000U) == 0x40000000U);
    assert(reg(atr + 4) == 9);
    assert(reg(atr + 0x20 + 0x10) == 0);
    assert((reg(atr + 0x20) & 0xfffff000U) == 0x30000000U);
    assert(reg(atr + 0x20 + 4) == 0);
    assert((reg(atr + 0x40) & 0xfffff000U) == 0);
    assert(reg(atr + 0x40 + 4) == 9);

    /* PERST# is GPIO26: byte lane two of GPIO register six must be output low,
     * then released high. Power GPIO32 is byte lane zero of register eight. */
    assert(((reg(0x13040018UL) >> 16) & 0x3f) == 0);
    assert(((reg(0x13040058UL) >> 16) & 0x7f) == 1);
    assert(((reg(0x13040020UL) >> 0) & 0x3f) == 0);
    assert(((reg(0x13040060UL) >> 0) & 0x7f) == 1);

    reset_model();
    struct cell *link = cell_at(0x10240000UL + 0x1b8, 1);
    link->value = 1U << 5;
    rc = rv_jh7110_pcie_start();
    assert(rc == 0);
    assert(strstr(logbuf, "pcie0: link up after") != 0);
    puts("jhmodel: FDT parse, no-link path and link-up path pass");
    return 0;
}
