/* Shared driver for the emulator's single-buffer Ethernet device.
 * NIC(k) accesses the machine's register, and NIC_DMA(p) gives its
 * physical RAM address. IRQ 4 delivers one frame and disarms RX. */
#define NET_MACLO 80
#define NET_MACHI 81
#define NET_TXADDR 82
#define NET_TXLEN 83
#define NET_RXADDR 84
#define NET_RXLEN 85
#define NET_RXCTL 86
#define NET_STAT 87

static struct netdev dev;
static u8 rxbuf[ETH_MAXFRAME];

static void tnic_promisc(struct netdev *d, int on)
{
    /* the emulator's user-network NIC already receives every frame */
    (void)d;
    (void)on;
}

static long tnic_xmit(struct netdev *d, u8 *frame, long len)
{
    NIC(NET_TXADDR) = NIC_DMA(frame);
    NIC(NET_TXLEN) = len;
    return len;
}

static void tnic_irq(void)
{
    long n = NIC(NET_RXLEN);
    if (n > 0 && n <= sizeof rxbuf) net_rx(&dev, rxbuf, n);
    NIC(NET_RXCTL) = 1;
}

static long tnic_init(void)
{
    if (!(NIC(NET_STAT) & 1)) return -ENODEV;
    long lo = NIC(NET_MACLO), hi = NIC(NET_MACHI);
    kmemset((char *)&dev, 0, sizeof dev);
    safestrcpy(dev.name, "eth0", 8);
    dev.mac[0] = (u8)(hi / 256 % 256);
    dev.mac[1] = (u8)(hi % 256);
    dev.mac[2] = (u8)(lo / 16777216 % 256);
    dev.mac[3] = (u8)(lo / 65536 % 256);
    dev.mac[4] = (u8)(lo / 256 % 256);
    dev.mac[5] = (u8)(lo % 256);
    dev.mtu = 1500;
    dev.up = 1;
    dev.xmit = tnic_xmit;
    dev.setpromisc = tnic_promisc;
    long r = irq_register(IRQ_NET, tnic_irq);
    if (r < 0) return r;
    if ((r = netdev_register(&dev)) < 0) { irq_register(IRQ_NET, 0); return r; }
    NIC(NET_RXADDR) = NIC_DMA(rxbuf);
    NIC(NET_RXCTL) = 1;
    return 0;
}
