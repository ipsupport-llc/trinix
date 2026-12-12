/* tnic.c - the x86-64 NIC driver as a loadable module: a
 * virtio-net PCI device over the modern or legacy interface
 * (os/kernel/arch/x86_64/virtio.c), eth0 for the inet4 module
 * (docs/NET.md, docs/PORT-X86-64.md). One receive and one
 * transmit queue, polling behind the IRQ the kernel routes here
 * (x_irq_route). No offload features are negotiated (only the
 * MAC's presence): no mergeable receive buffers, no checksum or
 * segmentation offload, so a received buffer is a 10-byte header
 * (12 with VIRTIO_F_VERSION_1's num_buffers field, which counts
 * for the modern interface) the driver skips and one frame.
 *
 * rc.net loads this as "tnic", the name the emulator machines'
 * driver also has (os/modules/tnic.h). */
#include "kernel.h"
#include "net.h"
#include "arch/x86_64/virtio.h"

#define NET_F_MAC 32                    /* VIRTIO_NET_F_MAC (feature 5) */
#define NRX 64                          /* receive buffers posted */
#define BUFLEN 2048                     /* a header and a whole frame */

static struct netdev dev;
static struct vio dv;
static struct vioq rxq, txq;
static int hdrlen = 10;                 /* 12 on the modern interface */
static u8 rxbufs[NRX * BUFLEN];
static u8 txbuf[BUFLEN], txhdr[12];

/* hand receive buffer i (descriptor i) to the device */
static void rx_post(int i)
{
    rxq.desc[i].addr = V2P((char *)rxbufs + i * BUFLEN);
    rxq.desc[i].len = BUFLEN;
    rxq.desc[i].flags = VD_WRITE;
    rxq.desc[i].next = 0;
    rxq.avail[2 + rxq.avail[1] % rxq.qsz] = (unsigned short)i;
    rxq.avail[1]++;
}

static void tnic_irq(void)
{
    NET_RX(&dev);
    vio_ack_line(vio_irq_line(&dv));    /* take the interrupt: ours and the line's other devices' */
    while (rxq.usedf[1] != rxq.last_used) {
        long at = 2 * (rxq.last_used % rxq.qsz);
        unsigned int *e = (unsigned int *)(rxq.usedf + 2) + at;
        long id = e[0], len = e[1];
        VQ_SEEN(rxq);
        if (id < NRX && len > hdrlen && len <= BUFLEN) {
            long flen = len - hdrlen;
            if (flen > ETH_MAXFRAME) flen = ETH_MAXFRAME;
            net_drop(&dev.rx_lock);
            net_rx(&dev, rxbufs + id * BUFLEN + hdrlen, flen);
            NET_RX(&dev);
            rx_post((int)id);
            vio_notify(&dv, &rxq);
        } else if (id < NRX) {
            rx_post((int)id);
            vio_notify(&dv, &rxq);
        }
    }
    net_drop(&dev.rx_lock);
    net_rx_done();                      /* TCP's held-back ACKs and wakeups for this batch */
}

static long tnic_xmit(struct netdev *d, u8 *frame, long len)
{
    (void)d;
    if (len < 0 || len > ETH_MAXFRAME) return -1;
    kmemcpy((char *)txbuf, (char *)frame, len);
    kmemset((char *)txhdr, 0, sizeof txhdr);
    txq.desc[0].addr = V2P((char *)txhdr);
    txq.desc[0].len = (unsigned int)hdrlen;
    txq.desc[0].flags = VD_NEXT;
    txq.desc[0].next = 1;
    txq.desc[1].addr = V2P((char *)txbuf);
    txq.desc[1].len = (unsigned int)len;
    txq.desc[1].flags = 0;
    txq.desc[1].next = 0;
    txq.avail[2 + txq.avail[1] % txq.qsz] = 0;
    txq.avail[1]++;
    vio_notify(&dv, &txq);
    long t0 = clock_ms();
    while (txq.usedf[1] == txq.last_used)
        if (clock_ms() - t0 > 1000) return -1;  /* the device is gone */
    VQ_SEEN(txq);
    return len;
}

long mod_init(void)
{
    if (vio_find(&dv, 0x1000, 0x1041) < 0) { kprintf("tnic: no virtio-net device\n"); return -ENODEV; }
    if (vio_begin(&dv, NET_F_MAC) < 0) return -ENODEV;
    hdrlen = dv.modern ? 12 : 10;
    if (vio_queue_setup(&dv, &rxq, 0) < 0 || vio_queue_setup(&dv, &txq, 1) < 0) return -ENODEV;
    vio_ready(&dv);
    kmemset((char *)&dev, 0, sizeof dev);
    safestrcpy(dev.name, "eth0", 8);
    for (int i = 0; i < 6; i++) dev.mac[i] = (u8)vio_cfg_read(&dv, i, 1);
    dev.mtu = 1500;
    dev.up = 1;
    dev.xmit = tnic_xmit;
    long r = irq_register(IRQ_NET, tnic_irq);
    if (r < 0) return r;
    /* polled too (net_tick): a PIC wake that races the timer's ack
     * must not leave a received frame (and the level interrupt
     * behind it) waiting for the next packet */
    if ((r = netdev_register_polled(&dev, tnic_irq, 0)) < 0) { irq_register(IRQ_NET, 0); return r; }
    for (int i = 0; i < NRX; i++) rx_post(i);
    vio_notify(&dv, &rxq);
    x_irq_route(vio_irq_line(&dv));     /* the interrupt line */
    vio_ack(&dv);
    return 0;
}

long mod_exit(void)
{
    vio_reset(&dv);                     /* the buffers go away */
    irq_register(IRQ_NET, 0);
    netdev_unregister(&dev);
    return 0;
}
