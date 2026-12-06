/* Model separate cached CPU and device views of the DMA memory. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "dwmac.h"

_Static_assert(sizeof(struct dw_desc) == 64, "descriptor stride");
_Static_assert(offsetof(struct dw_dma, rxbuf) % 64 == 0, "aligned RX buffers");
_Static_assert(offsetof(struct dw_dma, txbuf) % 64 == 0, "aligned TX buffers");

static _Alignas(64) struct dw_dma cpu;
static struct dw_dma ram;
static unsigned char dirty[sizeof(cpu) / 64];
static unsigned int regs[0x1164 / 4];
static int fences, flushed, mdio_busy, mdio_stuck, reset_stuck;
static int phy_addr, link_reads, unplugged, phy_status, tx_index, tx_error, tx_stuck;
static unsigned int phy_id;
static unsigned char packet[1514];
static long now;

static unsigned int low(const void *p) { return (unsigned int)(unsigned long)p; }
static long ms(void) { return ++now; }
static void fence(void) { fences++; }
static void copy(void *dst, const void *src, long n) { memcpy(dst, src, (size_t)n); }
static unsigned long sampled[3];

static void sample_line(unsigned long addr)
{
    assert(fences == 1 && flushed < 3);
    sampled[flushed++] = addr;
}

static void device_dirty(const void *ptr, size_t size)
{
    size_t off = (const unsigned char *)ptr - (const unsigned char *)&ram;
    assert(off % 64 == 0 && off + size <= sizeof(ram));
    for (size_t i = off; i < off + size; i += 64) dirty[i / 64] = 1;
}

static void flush_line(unsigned long addr)
{
    unsigned long off = addr - (unsigned long)&cpu;
    assert((fences & 1) && off % 64 == 0 && off < sizeof(cpu));
    unsigned char *a = (unsigned char *)&cpu + off, *b = (unsigned char *)&ram + off;
    if (dirty[off / 64]) {
        memcpy(a, b, 64);
        dirty[off / 64] = 0;
    } else memcpy(b, a, 64);
}

static void sync(unsigned long addr, long len) { rv_ccache_sync(addr, len, flush_line, fence); }

static unsigned int rd(int reg)
{
    if (reg == 0x200 && !mdio_stuck && mdio_busy-- <= 0) regs[reg / 4] &= ~1U;
    if (reg == 0x1000 && !reset_stuck) regs[reg / 4] &= ~1U;
    return regs[reg / 4];
}

static void mdio_start(unsigned int val)
{
    int addr = (val >> 21) & 31, reg = (val >> 16) & 31;
    assert((val & 0xffff) == 0x50d);
    mdio_busy = 1;
    unsigned int response = 0xffff;
    if (addr == phy_addr) {
        switch (reg) {
        case 2: response = phy_id >> 16; break;
        case 3: response = phy_id & 0xffff; break;
        case 1: response = link_reads++ && !unplugged ? 4 : 0; break;
        case 0x11: assert(link_reads >= 2); response = (unsigned int)phy_status; break;
        }
    }
    regs[0x204 / 4] = response;
}

static void wr(int reg, unsigned int val)
{
    assert(!(fences & 1));
    regs[reg / 4] = val;
    if (reg == 0x200) mdio_start(val);
    if (reg == 0x1120 && (regs[0x1104 / 4] & 1)) {
        struct dw_desc *desc = &ram.tx[tx_index];
        assert(desc->addr == low(cpu.txbuf[tx_index]));
        assert(desc->hi == 0 && desc->len == sizeof(packet));
        assert(desc->flags == (0xb0000000U | sizeof(packet)));
        assert(!memcmp(ram.txbuf[tx_index], packet, sizeof(packet)));
        if (!tx_stuck) {
            desc->flags = tx_error ? 0x8000 : 0;
            device_dirty(desc, 16);
        }
        tx_index = (tx_index + 1) % DW_TX_COUNT;
        assert(val == low(&cpu.tx[tx_index]));
    }
}

static void check_phy(struct dw_mac *mac)
{
    int full = 0;
    mdio_stuck = 1;
    assert(dw_mdio(mac, 0, 2) == -1);
    mdio_stuck = 0;
    phy_addr = 1;
    phy_id = 0x00000118;
    assert(!dw_find_phy(mac, 0));
    assert(dw_find_phy(mac, -1) == phy_id && mac->phy == 1);
    phy_status = 0x6000;
    assert(dw_link(mac, &full) == 100 && full && link_reads == 2);
    phy_status = 0;
    assert(dw_link(mac, &full) == 10 && !full);
    unplugged = 1;
    assert(dw_link(mac, &full) == 0);
    unplugged = 0;
    phy_addr = 0;
    phy_id = 0x4f51e91b;
    phy_status = 0xa000;
    assert(dw_find_phy(mac, 0) == phy_id);
    assert(dw_link(mac, &full) == 1000 && full);
}

static void check_rings(struct dw_mac *mac)
{
    const unsigned char address[6] = { 2, 4, 6, 8, 10, 12 };
    assert(dw_reset(mac) == 0);
    dw_start(mac, address, 1000, 1);
    assert(regs[0x300 / 4] == 0x80000c0a && regs[0x304 / 4] == 0x08060402);
    assert(regs[0x000 / 4] == 0x2003 && regs[0x1100 / 4] == (6 << 18));
    assert(regs[0x111c / 4] == low(cpu.rx) && regs[0x1114 / 4] == low(cpu.tx));
    assert(regs[0x1130 / 4] == 7 && regs[0x112c / 4] == 3);
    assert(regs[0x1128 / 4] == low(cpu.rx + DW_RX_COUNT));
    assert(regs[0x1134 / 4] == 0 && regs[0x0b4 / 4] == 0);
    for (int i = 0; i < 2 * DW_RX_COUNT; i++) {
        int index = i % DW_RX_COUNT;
        unsigned char *received = NULL;
        struct dw_desc *desc = &ram.rx[index];
        assert(dw_receive(mac, &received) == 0);
        assert(desc->flags == 0x81000000 && desc->hi == 0 && desc->len == 0);
        assert(desc->addr == low(cpu.rxbuf[index]));
        memset(packet, i + 1, sizeof(packet));
        memcpy(ram.rxbuf[index], packet, sizeof(packet));
        device_dirty(ram.rxbuf[index], sizeof(packet) + 4);
        desc->flags = 0x30000000U | (sizeof(packet) + 4);
        if (i == 2) desc->flags |= 0x8000;                  /* receive error */
        if (i == 3) desc->flags &= ~0x20000000U;            /* missing first */
        if (i == 4) desc->flags = 0x30000600U;              /* oversized */
        device_dirty(desc, 16);
        int len = dw_receive(mac, &received);
        if (i >= 2 && i <= 4) assert(len == -1);
        else assert(len == (int)sizeof(packet) && !memcmp(received, packet, sizeof(packet)));
        dw_refill(mac);
        assert(desc->flags == 0x81000000 && regs[0x1160 / 4] == 0x80);
        assert(regs[0x1128 / 4] == low(&cpu.rx[(index + 1) % DW_RX_COUNT]));
        tx_error = i == 3;
        assert(dw_transmit(mac, packet, sizeof(packet)) == (tx_error ? -1 : 0));
    }
    tx_stuck = 1;
    for (int i = 0; i < DW_TX_COUNT; i++) assert(dw_transmit(mac, packet, sizeof(packet)) == -1);
    assert(dw_transmit(mac, packet, sizeof(packet)) == -1 && tx_index == 0);
    reset_stuck = 1;
    assert(dw_stop(mac) == -1);
    reset_stuck = 0;
    assert(dw_stop(mac) == 0 && !regs[0x1104 / 4] && !regs[0x1108 / 4]);
}

int main(void)
{
    rv_ccache_sync(0x10000003fUL, 67, sample_line, fence);
    assert(fences == 2 && flushed == 3);
    assert(sampled[0] == 0x100000000UL && sampled[1] == 0x100000040UL && sampled[2] == 0x100000080UL);
    rv_ccache_sync(1, 0, sample_line, fence);
    assert(fences == 2 && flushed == 3);
    struct dw_mac mac = { rd, wr, ms, sync, copy, &cpu, 0, 0, 0 };
    check_phy(&mac);
    check_rings(&mac);
    puts("rv64gmac: MDIO link and timeouts, cache line fences, DMA RX/TX wrap, errors and stop passed");
    return 0;
}
