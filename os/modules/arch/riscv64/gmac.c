/* The JH7110 Ethernet port initialized by firmware, as eth0. */
#include "kernel.h"
#include "net.h"
#include "arch/riscv64/board.h"
#include "arch/riscv64/dwmac.h"

static struct netdev dev;
static struct dw_mac mac;
static long base, next_link;
static int link_speed, link_full, firmware_speed, stopping;
#define DMA_PAGES ((sizeof(struct dw_dma) + PAGE - 1) / PAGE)

static unsigned int reg_read(int reg) { return rv_mmio_read(base + reg); }
static void reg_write(int reg, unsigned int val) { rv_mmio_write(base + reg, val); }
static void dma_copy(void *dst, const void *src, long len) { kmemcpy(dst, (void *)src, len); }

static void gmac_receive(unsigned char *frame, int len)
{
    if (!dev.up) return;
    if (len < 0) dev.rx_dropped++;
    else net_rx(&dev, frame, len);
}

static void gmac_tx_errors(int n) { dev.tx_errors += n; }

static void gmac_irq(void)
{
    if (!stopping) dw_service(&mac, gmac_receive, gmac_tx_errors);
}

static void gmac_tick(void)
{
    if (stopping) return;
    long now = arch_clock_ms();
    if (now >= next_link) {
        next_link = now + 250;
        int full = 0, speed = dw_link(&mac, &full);
        /* RGMII uses the transmit divider that U-Boot set for its link. */
        if ((rv_hw.gmac_port == 0 && speed != firmware_speed) ||
            (rv_hw.gmac_port == 1 && speed == 1000)) speed = 0;
        if (speed != link_speed || (speed && full != link_full)) {
            dw_mac_link(&mac, speed, full);
            link_speed = speed;
            link_full = full;
            if (speed) kprintf("gmac: link %d Mb/s %s duplex\n", speed, full ? "full" : "half");
            else kprintf("gmac: link down\n");
        }
    }
    if (!mac.interrupts) gmac_irq();
}

static void gmac_promisc(struct netdev *d, int on)
{
    unsigned int v = reg_read(DW_MAC_FILTER);
    if (on) v |= 1U << 31;          /* RA: receive all frames */
    else v &= ~(1U << 31);
    reg_write(DW_MAC_FILTER, v);
    (void)d;
}

static long gmac_xmit(struct netdev *d, u8 *frame, long len)
{
    if (stopping || !link_speed) return -ENETDOWN;
    (void)d;
    return dw_transmit(&mac, frame, (int)len) < 0 ? -ENOBUFS : 0;
}

static void dma_free(void)
{
    long frame = V2P(mac.dma) / PAGE;
    for (int i = 0; i < (int)DMA_PAGES; i++) frame_unref(frame + i);
}

long mod_init(void)
{
    if (!rv_board || !rv_hw.gmac) return -ENODEV;
    if (!rv_hw.ccache || !(rv_hw.gmac_mac[0] | rv_hw.gmac_mac[1] | rv_hw.gmac_mac[2] |
                          rv_hw.gmac_mac[3] | rv_hw.gmac_mac[4] | rv_hw.gmac_mac[5])) {
        kprintf("gmac: need the FDT cache controller and MAC address\n");
        return -ENODEV;
    }
    if (rv_gmac_clocks() < 0) {
        kprintf("gmac: clock or reset handoff failed\n");
        return -EIO;
    }
    base = rv_device_va(RV_GMAC_SLOT, rv_hw.gmac);
    mac.read = reg_read;
    mac.write = reg_write;
    mac.ms = arch_clock_ms;
    mac.sync = rv_dma_sync;
    mac.copy = dma_copy;
    if ((reg_read(DW_MAC_VERSION) & 0xff) != 0x52 || dw_reset(&mac) < 0) {
        kprintf("gmac: MAC not ready, run U-Boot DHCP on this port\n");
        return -EIO;
    }
    unsigned int phy_id = dw_find_phy(&mac, rv_hw.gmac_phy);
    if (!phy_id) {
        kprintf("gmac: no Motorcomm PHY responding on MDIO\n");
        return -ENODEV;
    }
    link_speed = dw_link(&mac, &link_full);
    if (!link_speed || (rv_hw.gmac_port == 1 && link_speed == 1000)) {
        kprintf("gmac: PHY has no usable link, run U-Boot DHCP on this port\n");
        return -ENETDOWN;
    }
    firmware_speed = link_speed;
    mac.dma = (struct dw_dma *)frames_alloc((int)DMA_PAGES);
    if (!mac.dma) return -ENOMEM;
    if ((unsigned long)mac.dma + sizeof(struct dw_dma) >= 0x100000000UL) {
        dma_free();
        return -ENOMEM;
    }
    safestrcpy(dev.name, "eth0", sizeof dev.name);
    for (int i = 0; i < 6; i++) dev.mac[i] = rv_hw.gmac_mac[i];
    dev.mtu = 1500;
    dev.xmit = gmac_xmit;
    dev.setpromisc = gmac_promisc;
    int rc = netdev_register_polled(&dev, gmac_tick);
    if (rc < 0) { dma_free(); return rc; }
    if (rv_hw.gmac_irq) {
        rc = irq_register(IRQ_NET, gmac_irq);
        if (rc == 0) {
            rc = rv_gmac_irq_enable(1);
            if (rc < 0) irq_register(IRQ_NET, 0);
        }
        if (rc < 0) {
            kprintf("gmac: cannot use FDT interrupt %d\n", rv_hw.gmac_irq);
            netdev_unregister(&dev);
            dma_free();
            return rc;
        }
        mac.interrupts = 1;
    }
    next_link = arch_clock_ms() + 250;
    dw_start(&mac, dev.mac, link_speed, link_full);
    kprintf("gmac: port %d, PHY %d id %x, link %d Mb/s %s duplex\n",
            rv_hw.gmac_port, mac.phy, (int)phy_id, link_speed, link_full ? "full" : "half");
    if (mac.interrupts) kprintf("gmac: PLIC interrupt %d\n", rv_hw.gmac_irq);
    else kprintf("gmac: FDT has no interrupt, using polling\n");
    return 0;
}

long mod_exit(void)
{
    stopping = 1;
    if (mac.interrupts) rv_gmac_irq_enable(0);
    if (dw_stop(&mac) < 0) return -EBUSY;      /* keep its DMA memory pinned until reset */
    if (mac.interrupts) irq_register(IRQ_NET, 0);
    netdev_unregister(&dev);
    dma_free();
    return 0;
}
