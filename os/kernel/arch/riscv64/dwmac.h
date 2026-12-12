/* Synopsys GMAC 4/5, queue and channel zero; the MAC may insert checksums (tx_csum).
 * The register interface is also used by the host controller model. */
#ifndef RV_DWMAC_H
#define RV_DWMAC_H

#include "dma.h"

#define DW_MAC_CONFIG 0x000
#define DW_MAC_VERSION 0x110
#define DW_MAC_FILTER 0x008
#define DW_MAC_RX_QUEUE 0x0a0
#define DW_MAC_IRQ_ENABLE 0x0b4
#define DW_MDIO_ADDR 0x200
#define DW_MDIO_DATA 0x204
#define DW_MAC_ADDR_HI 0x300
#define DW_MAC_ADDR_LO 0x304
#define DW_MTL_TX_QUEUE 0xd00
#define DW_MTL_RX_QUEUE 0xd30
#define DW_DMA_MODE 0x1000
#define DW_DMA_BUS 0x1004
#define DW_DMA_CHAN 0x1100
#define DW_DMA_TX 0x1104
#define DW_DMA_RX 0x1108
#define DW_DMA_TX_BASE_HI 0x1110
#define DW_DMA_TX_BASE 0x1114
#define DW_DMA_RX_BASE_HI 0x1118
#define DW_DMA_RX_BASE 0x111c
#define DW_DMA_TX_TAIL 0x1120
#define DW_DMA_RX_TAIL 0x1128
#define DW_DMA_TX_COUNT 0x112c
#define DW_DMA_RX_COUNT 0x1130
#define DW_DMA_IRQ_ENABLE 0x1134
#define DW_DMA_STATUS 0x1160

#define DW_OWN (1U << 31)
#define DW_CONTEXT (1U << 30)
#define DW_FIRST (1U << 29)
#define DW_LAST (1U << 28)
#define DW_BUF_VALID (1U << 24)
#define DW_DESC_ERROR (1U << 15)
#define DW_RX_IOC (1U << 30)
#define DW_TX_IOC (1U << 31)
#define DW_TX_CIC_FULL (3U << 16)       /* TDES3 CIC: IPv4 header and TCP/UDP checksums, pseudo-header too */
#define DW_IRQ_TX 1U
#define DW_IRQ_RX (1U << 6)
#define DW_IRQ_RBU (1U << 7)
#define DW_IRQ_ABNORMAL (1U << 14)
#define DW_IRQ_NORMAL (1U << 15)
#define DW_IRQ_MASK (DW_IRQ_TX | DW_IRQ_RX | DW_IRQ_RBU | DW_IRQ_ABNORMAL | DW_IRQ_NORMAL)
#define DW_DMA_START 1U
#define DW_DMA_TX_OSP (1U << 4)         /* DMA_CH_TX_Control: work on the next frame before this one's status is written */
#define DW_MAC_TX_RX 3U
#define DW_MAC_IPC (1U << 27)           /* MAC_Configuration: check received IPv4/TCP/UDP checksums */
#define DW_RX_RS1V (1U << 26)           /* RDES3 (write-back): RDES1 holds the checksum status */
#define DW_RX1_IPCE (1U << 7)           /* RDES1: the TCP/UDP checksum is wrong */
#define DW_RX1_IPCB (1U << 6)           /* RDES1: the checker passed it by */
#define DW_RX1_IPV4 (1U << 4)
#define DW_RX1_IPHE (1U << 3)           /* RDES1: the IPv4 header is wrong */
#define DW_RX1_PT 7U                    /* RDES1: the payload, 1 UDP, 2 TCP */
#define DW_MAC_PORT_10_100 (1U << 15)
#define DW_MAC_FAST (1U << 14)
#define DW_MAC_DUPLEX (1U << 13)
#define DW_RX_COUNT 128                 /* 1000 Mb/s bursts in */
#define DW_TX_COUNT 128                 /* a router sends at 100 Mb/s what came at 1000 */
#define DW_FRAME_MAX 1514
#define DW_FRAME_MIN 14
#define DW_RX_FCS 4
#define DW_BUF_SIZE 1536

/* The JH7110 DMA AXI beat is 8 bytes. DSL=6 adds 48 bytes to each
 * 16-byte descriptor, so writes to adjacent entries cannot share a line. */
struct dw_desc {
    volatile unsigned int addr, hi, len, flags;
    unsigned char pad[RV_DMA_LINE - 16];
};

struct dw_dma {
    struct dw_desc rx[DW_RX_COUNT], tx[DW_TX_COUNT];
    unsigned char rxbuf[DW_RX_COUNT][DW_BUF_SIZE], txbuf[DW_TX_COUNT][DW_BUF_SIZE];
};

struct dw_mac {
    unsigned int (*read)(int reg);
    void (*write)(int reg, unsigned int value);
    long (*ms)(void);
    void (*sync)(unsigned long addr, long len);
    void (*copy)(void *dst, const void *src, long len);
    struct dw_dma *dma;                  /* page-aligned, identity-mapped RAM below 4 GiB */
    int phy, rx, tx, tx_head, tx_pending, interrupts;
    int tx_reaped_errors;               /* found by dw_transmit waiting for room, for dw_service */
    int tx_csum;                        /* the MAC fills in each frame's IPv4 and TCP/UDP checksums */
    int rx_csum_ok;                     /* dw_receive: the MAC found this frame's TCP/UDP checksum good */
    int rx_wrote;                       /* the frame just received was changed in place: dw_refill writes it back */
    unsigned int phy_id;                 /* what dw_find_phy found */
};

static int dw_wait(struct dw_mac *d, int reg, unsigned int mask, long ms)
{
    long end = d->ms() + ms;
    do {
        if (!(d->read(reg) & mask)) return 0;
    } while (d->ms() < end);
    return -1;
}

static int dw_mdio(struct dw_mac *d, int phy, int reg)
{
    if (dw_wait(d, DW_MDIO_ADDR, 1, 2) < 0) return -1;
    /* Clause 22 read using CSR clock / 124 (250–300 MHz input). */
    d->write(DW_MDIO_ADDR, (unsigned int)((phy << 21) | (reg << 16) | (5 << 8) | 13));
    if (dw_wait(d, DW_MDIO_ADDR, 1, 2) < 0) return -1;
    return (int)(d->read(DW_MDIO_DATA) & 0xffff);
}

static inline int dw_mdio_write(struct dw_mac *d, int phy, int reg, int value)
{
    if (dw_wait(d, DW_MDIO_ADDR, 1, 2) < 0) return -1;
    d->write(DW_MDIO_DATA, (unsigned int)value & 0xffff);
    d->write(DW_MDIO_ADDR, (unsigned int)((phy << 21) | (reg << 16) | (5 << 8) | 5));
    return dw_wait(d, DW_MDIO_ADDR, 1, 2);
}

/* a Motorcomm PHY's extended register (0x1e selects it, 0x1f holds it) */
static inline int dw_ext_read(struct dw_mac *d, int phy, int reg)
{
    return dw_mdio_write(d, phy, 0x1e, reg) < 0 ? -1 : dw_mdio(d, phy, 0x1f);
}

static inline int dw_ext_write(struct dw_mac *d, int phy, int reg, int value)
{
    return dw_mdio_write(d, phy, 0x1e, reg) < 0 ? -1 : dw_mdio_write(d, phy, 0x1f, value);
}

static unsigned int dw_phy_id(struct dw_mac *d, int phy)
{
    int hi = dw_mdio(d, phy, 2), lo = dw_mdio(d, phy, 3);
    if (hi < 0 || lo < 0) return 0;
    unsigned int id = ((unsigned int)hi << 16) | (unsigned int)lo;
    if (id == 0x4f51e91bU || id == 0x4f51e91aU ||               /* YT8531, YT8521 */
        id == 0x00000118U || id == 0x0000011aU || id == 0x00000128U) return id;   /* YT8512 */
    return 0;
}

static unsigned int dw_find_phy(struct dw_mac *d, int phy)
{
    int start = phy < 0 ? 0 : phy, end = phy < 0 ? 32 : phy + 1;
    for (int i = start; i < end; i++) {
        unsigned int id = dw_phy_id(d, i);
        if (id) { d->phy = i; d->phy_id = id; return id; }
    }
    return 0;
}

/* the link's speed in Mb/s (0: none) and duplex: a Motorcomm gigabit PHY
 * (YT8521/YT8531) from its own status register 0x11; any other (the
 * YT8512C on a VisionFive 2's port 1) from the standard registers: what
 * autonegotiation agreed (advertised & link partner), or the forced mode */
static int dw_link(struct dw_mac *d, int *full)
{
    if (dw_mdio(d, d->phy, 1) < 0) return 0;      /* clear latched link-down */
    int status = dw_mdio(d, d->phy, 1);
    if (status < 0 || !(status & 4)) return 0;
    if ((d->phy_id >> 16) != 0x4f51) {
        int bmcr = dw_mdio(d, d->phy, 0);
        if (bmcr < 0) return 0;
        if (!(bmcr & 0x1000)) {                    /* forced */
            *full = (bmcr & 0x0100) != 0;
            return bmcr & 0x2000 ? 100 : 10;
        }
        int adv = dw_mdio(d, d->phy, 4), lpa = dw_mdio(d, d->phy, 5);
        if (!(status & 0x20) || adv < 0 || lpa < 0) return 0;   /* not negotiated yet */
        int common = adv & lpa;
        if (common & 0x0100) { *full = 1; return 100; }
        if (common & 0x0080) { *full = 0; return 100; }
        if (common & 0x0040) { *full = 1; return 10; }
        if (common & 0x0020) { *full = 0; return 10; }
        return 0;
    }
    int mode = dw_mdio(d, d->phy, 0x11);
    if (mode < 0 || mode == 0xffff || (mode & 0x0200)) return 0;
    *full = (mode & 0x2000) != 0;
    switch (mode >> 14) {
    case 0: return 10;
    case 1: return 100;
    case 2: return 1000;
    }
    return 0;
}

static void dw_mac_link(struct dw_mac *d, int speed, int full)
{
    unsigned int cfg = 0;
    if (speed) cfg |= DW_MAC_TX_RX;
    if (speed && speed != 1000) cfg |= DW_MAC_PORT_10_100;
    if (speed == 100) cfg |= DW_MAC_FAST;
    if (full) cfg |= DW_MAC_DUPLEX;
    cfg |= DW_MAC_IPC;                 /* the MAC checks what it receives: rx_csum_ok */
    d->write(DW_MAC_CONFIG, cfg);      /* retain the FCS in received frames */
}

static int dw_reset(struct dw_mac *d)
{
    d->write(DW_DMA_MODE, 1);
    return dw_wait(d, DW_DMA_MODE, 1, 100);
}

/* Buffer i back to the DMA. Its cache lines are written back (and
 * dropped) only when the CPU may have written into it (dirty: at reset,
 * or a protocol changed the frame in place, rx_wrote): a dirty line
 * evicted later would land on what the DMA wrote. A frame only read
 * leaves clean lines, which dw_receive drops before the next read
 * anyway; skipping the write-back here halves the cache controller's
 * work a frame (24 lines at ~94 cycles each on the JH7110). */
static void dw_give_rx(struct dw_mac *d, int i, int dirty)
{
    struct dw_desc *desc = &d->dma->rx[i];
    unsigned long addr = (unsigned long)d->dma->rxbuf[i];
    if (dirty) d->sync(addr, DW_BUF_SIZE);
    desc->addr = (unsigned int)addr;
    desc->hi = desc->len = 0;
    desc->flags = DW_OWN | DW_BUF_VALID | (d->interrupts ? DW_RX_IOC : 0);
    d->sync((unsigned long)desc, RV_DMA_LINE);
}

static void dw_start(struct dw_mac *d, const unsigned char *mac, int speed, int full)
{
    unsigned int hi = ((unsigned int)mac[5] << 8) | mac[4];
    unsigned int lo = ((unsigned int)mac[3] << 24) | ((unsigned int)mac[2] << 16) |
                      ((unsigned int)mac[1] << 8) | mac[0];
    unsigned long tx = (unsigned long)d->dma->tx, rx = (unsigned long)d->dma->rx;
    d->write(DW_MAC_ADDR_HI, (1U << 31) | hi);
    d->write(DW_MAC_ADDR_LO, lo);
    d->write(DW_MAC_FILTER, 0);
    d->write(DW_MAC_RX_QUEUE, 2);     /* queue zero in DCB mode */
    d->write(DW_MAC_IRQ_ENABLE, 0);
    d->write(DW_DMA_IRQ_ENABLE, 0);
    /* 2 KiB, threshold mode: a frame starts on the wire once 64 bytes
     * of it are in the FIFO. Store and forward waits for all of it, and
     * the FIFO holds one full frame, so the MAC sent at 636 Mbit/s with
     * the TX ring full the whole time; threshold mode 870 (the VisionFive
     * 2 to a gigabit server, iperf3; Debian 943). Checksum insertion needs store and
     * forward (with it the rate fell back to 636), so tx_csum stays off. */
    d->write(DW_MTL_TX_QUEUE, (7U << 16) | (2U << 2) | (1U << 4));
    d->write(DW_MTL_RX_QUEUE, (7U << 20) | (1U << 5));
    d->write(DW_DMA_BUS, (1U << 0) | (1U << 3) | (1U << 2) | (1U << 1));
    d->write(DW_DMA_CHAN, 6U << 18);
    d->rx = d->tx = d->tx_head = d->tx_pending = 0;
    for (int i = 0; i < DW_TX_COUNT; i++) d->dma->tx[i].flags = 0;
    for (int i = 0; i < DW_RX_COUNT; i++) dw_give_rx(d, i, 1);
    d->sync(tx, DW_TX_COUNT * RV_DMA_LINE);
    d->write(DW_DMA_RX_BASE_HI, 0);
    d->write(DW_DMA_RX_BASE, (unsigned int)rx);
    d->write(DW_DMA_TX_BASE_HI, 0);
    d->write(DW_DMA_TX_BASE, (unsigned int)tx);
    d->write(DW_DMA_RX_COUNT, DW_RX_COUNT - 1);
    d->write(DW_DMA_TX_COUNT, DW_TX_COUNT - 1);
    d->write(DW_DMA_TX_TAIL, (unsigned int)tx);
    d->write(DW_DMA_RX_TAIL, (unsigned int)(rx + DW_RX_COUNT * RV_DMA_LINE));
    d->write(DW_DMA_RX, (16U << 16) | (DW_BUF_SIZE << 1) | DW_DMA_START);
    d->write(DW_DMA_TX, (16U << 16) | DW_DMA_TX_OSP | DW_DMA_START);
    if (d->interrupts) d->write(DW_DMA_IRQ_ENABLE, DW_IRQ_MASK);
    dw_mac_link(d, speed, full);
}

/* 0 while owned by DMA, -2 for metadata, -1 for a bad frame. */
static int dw_receive(struct dw_mac *d, unsigned char **frame)
{
    struct dw_desc *desc = &d->dma->rx[d->rx];
    d->sync((unsigned long)desc, RV_DMA_LINE);
    unsigned int flags = desc->flags;
    if (flags & DW_OWN) return 0;
    if (flags & DW_CONTEXT) return -2;
    int len = (int)(flags & 0x7fff) - DW_RX_FCS;
    if ((flags & (DW_FIRST | DW_LAST | DW_DESC_ERROR)) != (DW_FIRST | DW_LAST) ||
        len < DW_FRAME_MIN || len > DW_FRAME_MAX) return -1;
    *frame = d->dma->rxbuf[d->rx];
    d->sync((unsigned long)*frame, len);
    /* the MAC's own check of an IPv4 TCP or UDP frame: good, so the
     * protocol need not sum it again (a third of its receive cost) */
    unsigned int st = desc->hi;
    d->rx_csum_ok = (flags & DW_RX_RS1V) && (st & DW_RX1_IPV4) &&
                    !(st & (DW_RX1_IPCE | DW_RX1_IPCB | DW_RX1_IPHE)) &&
                    ((st & DW_RX1_PT) == 1 || (st & DW_RX1_PT) == 2);
    return len;
}

static void dw_refill(struct dw_mac *d)
{
    dw_give_rx(d, d->rx, d->rx_wrote);
    d->rx_wrote = 0;
    d->rx = (d->rx + 1) % DW_RX_COUNT;
    d->write(DW_DMA_RX_TAIL, (unsigned int)(unsigned long)&d->dma->rx[d->rx]);
}

static int dw_reap_tx(struct dw_mac *d);

/* the buffer the next dw_transmit sends from, for a frame built there;
 * 0 when the ring is full */
static unsigned char *dw_txbuf(struct dw_mac *d)
{
    if (d->tx_pending == DW_TX_COUNT) {
        d->tx_reaped_errors += dw_reap_tx(d);
        if (d->tx_pending == DW_TX_COUNT) return 0;
    }
    return d->dma->txbuf[d->tx];
}

static int dw_transmit(struct dw_mac *d, const unsigned char *frame, int len)
{
    if (len < DW_FRAME_MIN || len > DW_FRAME_MAX) return -1;
    if (d->tx_pending == DW_TX_COUNT) {
        /* The ring is full: the CPU fills it faster than the wire
         * empties it. Take what the DMA has sent; if nothing, the frame
         * is refused (gmac: -ENOBUFS) and TCP holds it until its next
         * ACK or tick, without waiting here under the big lock. */
        d->tx_reaped_errors += dw_reap_tx(d);
        if (d->tx_pending == DW_TX_COUNT) return -1;
    }
    unsigned char *buf = d->dma->txbuf[d->tx];
    struct dw_desc *desc = &d->dma->tx[d->tx];
    if (frame != buf) d->copy(buf, frame, len);   /* built in place (dw_txbuf): nothing to copy */
    d->sync((unsigned long)buf, len);
    desc->addr = (unsigned int)(unsigned long)buf;
    desc->hi = 0;
    desc->len = (unsigned int)len | (d->interrupts ? DW_TX_IOC : 0);
    desc->flags = DW_OWN | DW_FIRST | DW_LAST | (d->tx_csum ? DW_TX_CIC_FULL : 0) | (unsigned int)len;
    d->sync((unsigned long)desc, RV_DMA_LINE);
    d->tx_pending++;
    d->tx = (d->tx + 1) % DW_TX_COUNT;
    d->write(DW_DMA_TX_TAIL, (unsigned int)(unsigned long)&d->dma->tx[d->tx]);
    return 0;
}

static int dw_reap_tx(struct dw_mac *d)
{
    int errors = 0;
    for (int i = 0; i < DW_TX_COUNT && d->tx_pending; i++) {
        struct dw_desc *desc = &d->dma->tx[d->tx_head];
        d->sync((unsigned long)desc, RV_DMA_LINE);
        if (desc->flags & DW_OWN) break;
        if (desc->flags & DW_DESC_ERROR) errors++;
        d->tx_head = (d->tx_head + 1) % DW_TX_COUNT;
        d->tx_pending--;
    }
    return errors;
}

/* Acknowledge before draining so a new completion can raise another IRQ. */
static void dw_ack(struct dw_mac *d)
{
    unsigned int status = d->read(DW_DMA_STATUS) & DW_IRQ_MASK;
    if (status) d->write(DW_DMA_STATUS, status);
}

static void dw_service(struct dw_mac *d, void (*receive)(unsigned char *, int),
                       void (*tx_errors)(int))
{
    dw_ack(d);
    tx_errors(dw_reap_tx(d) + d->tx_reaped_errors);
    d->tx_reaped_errors = 0;
    for (int i = 0; i < DW_RX_COUNT; i++) {
        unsigned char *frame = 0;
        int len = dw_receive(d, &frame);
        if (!len) break;
        if (len != -2) receive(frame, len);
        dw_refill(d);
    }
}

static int dw_stop(struct dw_mac *d)
{
    d->write(DW_DMA_IRQ_ENABLE, 0);
    d->write(DW_MAC_CONFIG, 0);
    d->write(DW_DMA_TX, 0);
    d->write(DW_DMA_RX, 0);
    return dw_reset(d);
}

#endif
