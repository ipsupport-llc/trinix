/* gmac - the JH7110's Ethernet ports (Synopsys GMAC 5.20), eth0 and eth1
 * in port order: port 0 (RGMII, a YT8531C on the VisionFive 2 v1.2A) and
 * port 1 (RMII, a YT8512C, or RGMII on later boards), each as the device
 * tree describes it (gmac=N on the command line keeps only port N).
 *
 * The kernel brings a port up itself (gmacclk.c: clocks, resets, the
 * interface select), whatever the firmware did or did not do, sets the
 * PHY's RGMII delays from the tree (rx-, tx-internal-delay-ps, the way
 * Linux's Motorcomm driver reads them) and follows the link: a port is
 * there without a cable, and the transmit clock and the MAC's speed
 * change with the link's. */
#include "kernel.h"
#include "net.h"
#include "arch/riscv64/board.h"
#include "arch/riscv64/dwmac.h"

#define DMA_PAGES ((sizeof(struct dw_dma) + PAGE - 1) / PAGE)

static struct port {
    int n;                             /* the port number, 0 or 1 */
    long base;
    struct netdev dev;
    struct dw_mac mac;
    unsigned int phy_id;
    int speed, full, on;
    long next_link;
} ports[2];
static int stopping, nports;

static unsigned int rd0(int reg) { return rv_mmio_read(ports[0].base + reg); }
static unsigned int rd1(int reg) { return rv_mmio_read(ports[1].base + reg); }
static void wr0(int reg, unsigned int v) { rv_mmio_write(ports[0].base + reg, v); }
static void wr1(int reg, unsigned int v) { rv_mmio_write(ports[1].base + reg, v); }
static void dma_copy(void *dst, const void *src, long len) { kmemcpy(dst, (void *)src, len); }

static void receive(struct port *p, unsigned char *frame, int len)
{
    if (!p->dev.up) return;
    if (len < 0) p->dev.rx_dropped++;
    else {
        net_rx_csum = p->mac.rx_csum_ok;   /* the MAC checked it: inet4 need not sum it */
        net_rx_wrote = 0;
        net_rx(&p->dev, frame, len);
        net_rx_csum = 0;
        p->mac.rx_wrote = net_rx_wrote;    /* changed in place: written back before the DMA has it again */
    }
}
static void rx0(unsigned char *f, int len) { receive(&ports[0], f, len); }
static void rx1(unsigned char *f, int len) { receive(&ports[1], f, len); }
static void txerr0(int n) { ports[0].dev.tx_errors += n; }
static void txerr1(int n) { ports[1].dev.tx_errors += n; }

/* both ports' interrupts come here (one IRQ_NET): service whichever is on */
static void gmac_irq(void)
{
    if (stopping) return;
    if (ports[0].on) dw_service(&ports[0].mac, rx0, txerr0);
    if (ports[1].on) dw_service(&ports[1].mac, rx1, txerr1);
    net_rx_done();
}

static void link_check(struct port *p, long now)
{
    if (now < p->next_link) return;
    p->next_link = now + 250;
    int full = 0, speed = dw_link(&p->mac, &full);
    if (rv_hw.gmac[p->n].rmii && speed == 1000) speed = 0;
    if (speed == p->speed && (!speed || full == p->full)) return;
    if (speed && rv_gmac_speed(p->n, speed) < 0) {
        kprintf("gmac: %s: no transmit clock for %d Mb/s\n", p->dev.name, speed);
        speed = 0;
    }
    dw_mac_link(&p->mac, speed, full);
    p->speed = speed;
    p->full = full;
    p->dev.nocarrier = !speed;
    if (speed) kprintf("gmac: %s: link %d Mb/s %s duplex\n", p->dev.name, speed, full ? "full" : "half");
    else kprintf("gmac: %s: link down\n", p->dev.name);
}

static void gmac_tick(void)
{
    if (stopping) return;
    long now = arch_clock_ms();
    for (int i = 0; i < 2; i++) if (ports[i].on) link_check(&ports[i], now);
    if (!ports[0].mac.interrupts && !ports[1].mac.interrupts) gmac_irq();
}

static struct port *port_of(struct netdev *d)
{
    return d == &ports[0].dev ? &ports[0] : &ports[1];
}

static void gmac_promisc(struct netdev *d, int on)
{
    struct port *p = port_of(d);
    unsigned int v = p->mac.read(DW_MAC_FILTER);
    p->mac.write(DW_MAC_FILTER, on ? v | 1U << 31 : v & ~(1U << 31));   /* RA: receive all */
}

static long gmac_xmit(struct netdev *d, u8 *frame, long len)
{
    struct port *p = port_of(d);
    if (stopping || !p->speed) return -ENETDOWN;
    return dw_transmit(&p->mac, frame, (int)len) < 0 ? -ENOBUFS : 0;
}

/* the next DMA buffer: TCP builds its segments there (net_txbuf) */
static u8 *gmac_txbuf(struct netdev *d)
{
    struct port *p = port_of(d);
    if (stopping || !p->speed) return 0;
    return dw_txbuf(&p->mac);
}

/* a YT8531's RGMII delays from the tree; other PHYs keep theirs */
static void phy_delays(struct port *p)
{
    struct rv_gmac *g = &rv_hw.gmac[p->n];
    if (g->rmii || (p->phy_id >> 16) != 0x4f51 || (g->rx_delay_ps < 0 && g->tx_delay_ps < 0)) return;
    int rx_en = 0, rx_sel = -1, tx_sel = -1;
    if (g->rx_delay_ps >= 1900) { rx_en = 1; rx_sel = (int)((g->rx_delay_ps - 1900 + 75) / 150); }
    else if (g->rx_delay_ps >= 0) rx_sel = (int)((g->rx_delay_ps + 75) / 150);
    if (g->tx_delay_ps >= 0) tx_sel = (int)((g->tx_delay_ps + 75) / 150);
    if (rx_sel > 15) rx_sel = 15;
    if (tx_sel > 15) tx_sel = 15;
    int chip = dw_ext_read(&p->mac, p->mac.phy, 0xa001), cfg = dw_ext_read(&p->mac, p->mac.phy, 0xa003);
    if (chip < 0 || cfg < 0) return;
    if (rx_sel >= 0) {
        chip = rx_en ? chip | 0x100 : chip & ~0x100;        /* RXC_DLY_EN: 1.9 ns more */
        cfg = (cfg & ~(0xf << 10)) | rx_sel << 10;
    }
    if (tx_sel >= 0) cfg = (cfg & ~0xf) | tx_sel;          /* the gigabit transmit delay */
    dw_ext_write(&p->mac, p->mac.phy, 0xa001, chip);
    dw_ext_write(&p->mac, p->mac.phy, 0xa003, cfg);
}

static void dma_free(struct port *p)
{
    if (!p->mac.dma) return;
    long frame = V2P(p->mac.dma) / PAGE;
    for (int i = 0; i < (int)DMA_PAGES; i++) frame_unref(frame + i);
    p->mac.dma = 0;
}

static long port_start(int n, int unit)
{
    struct port *p = &ports[n];
    struct rv_gmac *g = &rv_hw.gmac[n];
    p->n = n;
    int st = rv_gmac_start(n);
    if (st < 0) {
        kprintf("gmac: port %d: clocks, resets or interface mode not set\n", n);
        return -EIO;
    }
    if (st == 1) {
        kprintf("gmac: port %d: not described for this board by the device tree (U-Boot's?): "
                "not used; Linux's device tree (vf2.dtb) has both ports\n", n);
        return -ENODEV;
    }
    p->base = rv_io_va(g->base);
    p->mac.read = n ? rd1 : rd0;
    p->mac.write = n ? wr1 : wr0;
    p->mac.ms = arch_clock_ms;
    p->mac.sync = rv_dma_sync;
    p->mac.copy = dma_copy;
    if (!p->base || (p->mac.read(DW_MAC_VERSION) & 0xff) != 0x52 || dw_reset(&p->mac) < 0) {
        kprintf("gmac: port %d: the MAC did not come out of reset\n", n);
        return -EIO;
    }
    p->phy_id = dw_find_phy(&p->mac, g->phy);
    if (!p->phy_id) {
        kprintf("gmac: port %d: no PHY answers on its MDIO bus\n", n);
        return -ENODEV;
    }
    phy_delays(p);
    p->mac.dma = (struct dw_dma *)frames_alloc((int)DMA_PAGES);
    if (!p->mac.dma) return -ENOMEM;
    if ((unsigned long)p->mac.dma + sizeof(struct dw_dma) >= 0x100000000UL) { dma_free(p); return -ENOMEM; }
    safestrcpy(p->dev.name, "eth0", sizeof p->dev.name);
    p->dev.name[3] = (char)('0' + unit);
    for (int i = 0; i < 6; i++) p->dev.mac[i] = g->mac[i];
    if (!(g->mac[0] | g->mac[1] | g->mac[2] | g->mac[3] | g->mac[4] | g->mac[5])) {
        /* no address for this port: port 0's, locally administered */
        for (int i = 0; i < 6; i++) p->dev.mac[i] = rv_hw.gmac[0].mac[i];
        p->dev.mac[0] |= 2;
        p->dev.mac[5] ^= (unsigned char)n;
    }
    p->dev.mtu = 1500;
    p->mac.tx_csum = 0;                /* insertion works (checked) but needs store and forward: dwmac.h */
    p->dev.offload = 0;
    p->dev.nocarrier = 1;                     /* until the PHY reports a link */
    p->dev.xmit = gmac_xmit;
    p->dev.txbuf = gmac_txbuf;
    p->dev.setpromisc = gmac_promisc;
    int rc = nports ? netdev_register(&p->dev) : netdev_register_polled(&p->dev, gmac_tick);
    if (rc < 0) { dma_free(p); return rc; }
    p->mac.interrupts = g->irq > 0;
    p->speed = 0;
    p->next_link = 0;
    dw_start(&p->mac, p->dev.mac, 0, 0);      /* off until the link is up */
    p->on = 1;
    nports++;
    kprintf("gmac: %s: port %d, %s, PHY %d id %x%s\n", p->dev.name, n, g->rmii ? "RMII" : "RGMII",
            p->mac.phy, (int)p->phy_id, p->mac.interrupts ? "" : ", polled");
    return 0;
}

long mod_init(void)
{
    if (!rv_board || (!rv_hw.gmac[0].base && !rv_hw.gmac[1].base)) return -ENODEV;
    if (!rv_hw.ccache || !(rv_hw.gmac[0].mac[0] | rv_hw.gmac[0].mac[1] | rv_hw.gmac[0].mac[2] |
                           rv_hw.gmac[0].mac[3] | rv_hw.gmac[0].mac[4] | rv_hw.gmac[0].mac[5] |
                           rv_hw.gmac[1].mac[0] | rv_hw.gmac[1].mac[1] | rv_hw.gmac[1].mac[2] |
                           rv_hw.gmac[1].mac[3] | rv_hw.gmac[1].mac[4] | rv_hw.gmac[1].mac[5])) {
        kprintf("gmac: need the FDT cache controller and a MAC address\n");
        return -ENODEV;
    }
    int unit = 0;
    for (int n = 0; n < 2; n++)
        if (rv_hw.gmac[n].base && port_start(n, unit) == 0) unit++;
    if (!nports) return -ENODEV;
    int irqs = 0;
    for (int n = 0; n < 2; n++) irqs |= ports[n].on && ports[n].mac.interrupts;
    if (irqs) {
        long rc = irq_register(IRQ_NET, gmac_irq);
        for (int n = 0; n < 2 && rc == 0; n++)
            if (ports[n].on && ports[n].mac.interrupts) {
                rc = rv_gmac_irq_enable(n, 1);
                if (rc == 0) ports[n].mac.write(DW_DMA_IRQ_ENABLE, DW_IRQ_MASK);
                else kprintf("gmac: port %d: cannot use FDT interrupt %d\n", n, rv_hw.gmac[n].irq);
            }
        for (int n = 0; n < 2; n++)
            if (ports[n].on && ports[n].mac.interrupts) kprintf("gmac: %s: PLIC interrupt %d\n", ports[n].dev.name, rv_hw.gmac[n].irq);
    }
    return 0;
}

long mod_exit(void)
{
    stopping = 1;
    for (int n = 0; n < 2; n++) {
        struct port *p = &ports[n];
        if (!p->on) continue;
        if (p->mac.interrupts) rv_gmac_irq_enable(n, 0);
        if (dw_stop(&p->mac) < 0) return -EBUSY;      /* keep its DMA memory pinned until reset */
    }
    irq_register(IRQ_NET, 0);
    for (int n = 0; n < 2; n++) {
        struct port *p = &ports[n];
        if (!p->on) continue;
        netdev_unregister(&p->dev);
        dma_free(p);
        p->on = 0;
    }
    nports = 0;
    return 0;
}
