/* Shared driver for the emulator's single-buffer Ethernet cards, up to
 * TNIC_MAX of them: card k's registers are TNIC_STRIDE * k above card
 * 0's. NIC(k) accesses the machine's register, and NIC_DMA(p) gives its
 * physical RAM address. IRQ 4, shared by the cards, delivers one frame
 * on a card and disarms that card's RX. */
#define NET_MACLO 80
#define NET_MACHI 81
#define NET_TXADDR 82
#define NET_TXLEN 83
#define NET_RXADDR 84
#define NET_RXLEN 85
#define NET_RXCTL 86
#define NET_STAT 87
#define TNIC_MAX 4
#define TNIC_STRIDE 32

#define CARD(c, r) NIC((r) + TNIC_STRIDE * (c)->k)

struct tnic {
    struct netdev dev;              /* first: xmit gets it back */
    long k;
    u8 rxbuf[ETH_MAXFRAME];
};

static struct tnic card[TNIC_MAX];
static long ncards;

static void tnic_promisc(struct netdev *d, int on)
{
    /* the emulator's cards already receive every frame */
    (void)d;
    (void)on;
}

static long tnic_xmit(struct netdev *d, u8 *frame, long len)
{
    struct tnic *c = (struct tnic *)d;
    CARD(c, NET_TXADDR) = NIC_DMA(frame);
    CARD(c, NET_TXLEN) = len;
    return len;
}

/* the IRQ is acknowledged before this runs: a frame that lands on a
 * card after we looked raises it again */
static void tnic_irq(void)
{
    for (long i = 0; i < ncards; i++) {
        struct tnic *c = &card[i];
        NET_RX(&c->dev);
        long n = CARD(c, NET_RXLEN);
        net_drop(&c->dev.rx_lock);
        if (n <= 0) continue;               /* still armed, nothing came */
        if (n <= sizeof c->rxbuf) net_rx(&c->dev, c->rxbuf, n);
        NET_RX(&c->dev);
        CARD(c, NET_RXCTL) = 1;
        net_drop(&c->dev.rx_lock);
    }
    net_rx_done();
}

static void tnic_stop(void)
{
    for (long i = 0; i < ncards; i++) {
        CARD(&card[i], NET_RXCTL) = 0;      /* disarm: rxbuf goes away */
        netdev_unregister(&card[i].dev);
    }
    ncards = 0;
}

static long tnic_init(void)
{
    kmemset((char *)card, 0, sizeof card);
    for (long k = 0; k < TNIC_MAX; k++) {
        struct tnic *c = &card[k];
        c->k = k;
        if (!(CARD(c, NET_STAT) & 1)) break;
        long lo = CARD(c, NET_MACLO), hi = CARD(c, NET_MACHI);
        safestrcpy(c->dev.name, "eth0", 8);
        c->dev.name[3] = (char)('0' + k);
        c->dev.mac[0] = (u8)(hi / 256 % 256);
        c->dev.mac[1] = (u8)(hi % 256);
        c->dev.mac[2] = (u8)(lo / 16777216 % 256);
        c->dev.mac[3] = (u8)(lo / 65536 % 256);
        c->dev.mac[4] = (u8)(lo / 256 % 256);
        c->dev.mac[5] = (u8)(lo % 256);
        c->dev.mtu = 1500;
        c->dev.up = 1;
        c->dev.xmit = tnic_xmit;
        c->dev.setpromisc = tnic_promisc;
        long r = netdev_register(&c->dev);
        if (r < 0) { tnic_stop(); return r; }
        ncards++;
    }
    if (!ncards) return -ENODEV;
    long r = irq_register(IRQ_NET, tnic_irq);
    if (r < 0) { tnic_stop(); return r; }
    for (long i = 0; i < ncards; i++) {
        CARD(&card[i], NET_RXADDR) = NIC_DMA(card[i].rxbuf);
        CARD(&card[i], NET_RXCTL) = 1;
    }
    return 0;
}
