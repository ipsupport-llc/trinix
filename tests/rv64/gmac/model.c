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
static unsigned int phy_id, acked, phy_lpa;
static int received, bad_frames, errors;
static unsigned char packet[1514];
static long now;

static unsigned int low(const void *p) { return (unsigned int)(unsigned long)p; }
static long ms(void) { return ++now; }
static void fence(void) { fences++; }
static int copies;
static void copy(void *dst, const void *src, long n) { copies++; memcpy(dst, src, (size_t)n); }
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
        case 1: response = link_reads++ && !unplugged ? 0x24 : 0; break;   /* link, autonegotiation complete */
        case 0: response = 0x1000; break;                                    /* autonegotiation on */
        case 4: response = 0x01e1; break;                                    /* 10/100, half and full */
        case 5: response = phy_lpa; break;
        case 0x11: assert(link_reads >= 2); response = (unsigned int)phy_status; break;
        }
    }
    regs[0x204 / 4] = response;
}

static void wr(int reg, unsigned int val)
{
    assert(!(fences & 1));
    if (reg == DW_DMA_STATUS) {
        assert((val & ~regs[reg / 4]) == 0);     /* write-one-to-clear */
        regs[reg / 4] &= ~val;
        acked |= val;
        return;
    }
    regs[reg / 4] = val;
    if (reg == 0x200) mdio_start(val);
    if (reg == 0x1120 && (regs[0x1104 / 4] & 1)) {
        struct dw_desc *desc = &ram.tx[tx_index];
        assert(desc->addr == low(cpu.txbuf[tx_index]));
        assert(desc->hi == 0 && desc->len == (DW_TX_IOC | sizeof(packet)));
        assert(desc->flags == (0xb0000000U | sizeof(packet)));
        assert(!memcmp(ram.txbuf[tx_index], packet, sizeof(packet)));
        if (!tx_stuck) {
            desc->flags = tx_error ? 0x8000 : 0;
            device_dirty(desc, 16);
            regs[DW_DMA_STATUS / 4] |= DW_IRQ_TX | DW_IRQ_NORMAL;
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
    phy_lpa = 0x01e1;                 /* a generic PHY (YT8512C-like): the standard registers */
    assert(dw_link(mac, &full) == 100 && full && link_reads == 2);
    phy_lpa = 0x0021;
    assert(dw_link(mac, &full) == 10 && !full);
    phy_lpa = 0x00a1;
    assert(dw_link(mac, &full) == 100 && !full);
    unplugged = 1;
    assert(dw_link(mac, &full) == 0);
    unplugged = 0;
    phy_addr = 0;
    phy_id = 0x4f51e91b;
    phy_status = 0xa000;
    assert(dw_find_phy(mac, 0) == phy_id);
    assert(dw_link(mac, &full) == 1000 && full);
}

static void deliver(unsigned char *frame, int len)
{
    int burst = received / DW_RX_COUNT;
    int index = received++ % DW_RX_COUNT;
    if (burst && index >= 2 && index <= 4) { assert(len == -1); bad_frames++; }
    else {
        assert(len == (int)sizeof(packet));
        for (int i = 0; i < len; i++) assert(frame[i] == index + 1);
    }
}

static void tx_errors(int n) { errors += n; }

static void interrupt(struct dw_mac *mac)
{
    assert(regs[DW_DMA_STATUS / 4] & regs[DW_DMA_IRQ_ENABLE / 4]);
    dw_service(mac, deliver, tx_errors);
    assert(!(regs[DW_DMA_STATUS / 4] & regs[DW_DMA_IRQ_ENABLE / 4]));
}

static void check_rings(struct dw_mac *mac)
{
    const unsigned char address[6] = { 2, 4, 6, 8, 10, 12 };
    assert(dw_reset(mac) == 0);
    dw_start(mac, address, 1000, 1);
    assert(regs[0x1134 / 4] == 0 && ram.rx[0].flags == 0x81000000);
    assert(dw_stop(mac) == 0);

    mac->interrupts = 1;
    dw_start(mac, address, 1000, 1);
    assert(regs[0x300 / 4] == 0x80000c0a && regs[0x304 / 4] == 0x08060402);
    assert(regs[0x000 / 4] == (0x2003 | (1U << 27)) && regs[0x1100 / 4] == (6 << 18));
    assert(regs[0x111c / 4] == low(cpu.rx) && regs[0x1114 / 4] == low(cpu.tx));
    assert(regs[0x1130 / 4] == DW_RX_COUNT - 1 && regs[0x112c / 4] == DW_TX_COUNT - 1);
    assert(regs[0x1128 / 4] == low(cpu.rx + DW_RX_COUNT));
    assert(regs[0x1134 / 4] == DW_IRQ_MASK && regs[0x0b4 / 4] == 0);
    for (int burst = 0; burst < 2; burst++) {
        unsigned char *frame = NULL;
        assert(dw_receive(mac, &frame) == 0);
        for (int i = 0; i < DW_RX_COUNT; i++) {
            struct dw_desc *desc = &ram.rx[i];
            assert(desc->flags == 0xc1000000 && desc->hi == 0 && desc->len == 0);
            assert(desc->addr == low(cpu.rxbuf[i]));
            memset(ram.rxbuf[i], i + 1, sizeof(packet));
            device_dirty(ram.rxbuf[i], sizeof(packet) + 4);
            desc->flags = 0x30000000U | (sizeof(packet) + 4);
            if (burst && i == 2) desc->flags |= 0x8000;             /* receive error */
            if (burst && i == 3) desc->flags &= ~0x20000000U;       /* missing first */
            if (burst && i == 4) desc->flags = 0x30000600U;         /* oversized */
            device_dirty(desc, 16);
        }
        for (int i = 0; i < DW_TX_COUNT; i++) {
            tx_error = i == 3;
            assert(dw_transmit(mac, packet, sizeof(packet)) == 0);
        }
        tx_error = 0;
        /* a full ring takes what the DMA has sent: here everything, so the
         * frame goes, and the error dw_transmit reaped reaches dw_service */
        assert(dw_transmit(mac, packet, sizeof(packet)) == 0);
        regs[DW_DMA_STATUS / 4] |= DW_IRQ_RX | DW_IRQ_RBU | DW_IRQ_NORMAL | DW_IRQ_ABNORMAL;
        interrupt(mac);
        assert(acked == DW_IRQ_MASK && mac->tx_pending == 0 && mac->rx == 0);
        assert(received == (burst + 1) * DW_RX_COUNT && errors == burst + 1);
        assert(bad_frames == burst * 3);
        assert(regs[0x1128 / 4] == low(cpu.rx));
    }
    /* a frame built in the next DMA buffer (dw_txbuf: TCP's segments)
     * goes out without the driver's copy; another frame is copied */
    {
        int before = copies;
        unsigned char *b = dw_txbuf(mac);
        assert(b == mac->dma->txbuf[mac->tx]);
        memcpy(b, packet, sizeof(packet));
        assert(dw_transmit(mac, b, sizeof(packet)) == 0 && copies == before);
        assert(dw_transmit(mac, packet, sizeof(packet)) == 0 && copies == before + 1);
        dw_reap_tx(mac);
        assert(mac->tx_pending == 0);
    }
    tx_stuck = 1;
    int first = tx_index;
    for (int i = 0; i < DW_TX_COUNT; i++) assert(dw_transmit(mac, packet, sizeof(packet)) == 0);
    assert(dw_transmit(mac, packet, sizeof(packet)) == -1 && tx_index == first);   /* nothing sent: refused */
    assert(dw_reap_tx(mac) == 0 && mac->tx_pending == DW_TX_COUNT);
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
    struct dw_mac mac = { .read = rd, .write = wr, .ms = ms, .sync = sync, .copy = copy, .dma = &cpu };
    check_phy(&mac);
    check_rings(&mac);
    puts("rv64gmac: MDIO link and timeouts, cache line fences, DMA IRQ acknowledgement, RX/TX bursts and wrap, errors and stop passed");
    return 0;
}
