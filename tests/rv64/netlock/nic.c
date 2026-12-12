/* Test fixture for QEMU virt only. Two modern virtio-mmio NICs in
 * slots 0 and 1 share the UART's mapped megapage. Use the board's
 * two Ethernet interrupt slots to test the normal PLIC path. */
#include "kernel.h"
#include "net.h"
#include "arch/riscv64/board.h"

#define N 64
#define SIZE 2048
struct desc { long addr; unsigned int len; unsigned short flags, next; };
struct queue {
    struct desc d[N];
    unsigned short flags, head, avail[N], unused, pad;
    volatile unsigned short status, tail;
    volatile unsigned int used[2*N];
    unsigned short last;
    u8 data[N][SIZE];
};
struct port {
    struct netdev dev;
    long base;
    struct queue rx, tx;
};
static struct port ports[2];
static long active[2], overlap;

static void wr(struct port *p, int reg, unsigned int v) { rv_mmio_write(p->base + reg, v); }
static unsigned int rd(struct port *p, int reg) { return rv_mmio_read(p->base + reg); }

static void address(struct port *p, int reg, void *addr)
{
    unsigned long a = (unsigned long)addr;          /* identity mapped */
    wr(p, reg, a);
    wr(p, reg + 4, a >> 32);
}

static void post(struct queue *q, int i)
{
    q->avail[q->head % N] = i;
    rv_io_fence();
    q->head++;
    rv_io_fence();
}

static void setup(struct port *p, struct queue *q, int tx)
{
    wr(p, 0x30, tx);
    wr(p, 0x38, N);
    address(p, 0x80, q->d);
    address(p, 0x90, &q->flags);
    address(p, 0xa0, (void *)&q->status);
    q->flags = tx;                           /* no TX interrupts */
    for (int i = 0; i < N; i++) {
        q->d[i].addr = (long)q->data[i];
        q->d[i].flags = tx ? 0 : 2;
        q->d[i].len = SIZE;
        if (!tx) post(q, i);
    }
    wr(p, 0x44, 1);
}

static long send_frame(struct netdev *d, u8 *data, long n)
{
    struct port *p = (struct port *)d;
    struct queue *q = &p->tx;
    if (n > ETH_MAXFRAME) return -EMSGSIZE;
    int i = q->head % N;
    if ((unsigned short)(q->head - q->tail) >= N) return -ENOBUFS;
    rv_io_fence();
    kmemcpy(q->data[i] + 12, data, n);
    q->d[i].len = n + 12;
    post(q, i);
    wr(p, 0x50, 1);
    return n;
}

static void receive(void)
{
    for (int j = 0; j < 2; j++) {
        struct port *p = &ports[j];
        if (net_port[arch_hartid()] != j + 1) continue;
        if (bkl_owner == arch_hartid() + 1) panic("NIC interrupt under BKL");
        NET_RX(&p->dev);
        if (!(rd(p, 0x60) & 1)) { net_drop(&p->dev.rx_lock); continue; }
        wr(p, 0x64, 1);
        struct queue *q = &p->rx;
        unsigned short end = q->tail;
        rv_io_fence();
        while (q->last != end) {
            int k = 2 * (q->last % N);
            unsigned int i = q->used[k], n = q->used[k+1];
            q->last++;
            if (i >= N) panic("virt rx id");
            net_drop(&p->dev.rx_lock);
            if (n > 12 && n <= SIZE) {
                arch_cas(&active[j], 0, 1);
                if (arch_cas(&active[1-j], 0, 0)) net_add(&overlap, 1);
                net_rx(&p->dev, q->data[i] + 12, n - 12);
                arch_cas(&active[j], 1, 0);
            }
            NET_RX(&p->dev);
            post(q, i);
        }
        wr(p, 0x50, 0);
        net_drop(&p->dev.rx_lock);
    }
    net_rx_done();
}

long mod_init(void)
{
    if (!rv_board || rv_hw.uart != 0x10000000) return -ENODEV;
    for (int j = 0; j < 2; j++) {
        struct port *p = &ports[j];
        p->base = RV_IO_VA + (j + 1) * 4096;
        if (rd(p, 4) != 2 || rd(p, 8) != 1 || rv_hw.gmac[j].irq > 0) return -ENODEV;
    }
    if (irq_register(IRQ_NET, receive)) return -EBUSY;
    for (int j = 0; j < 2; j++) {
        struct port *p = &ports[j];
        wr(p, 0x70, 0);
        wr(p, 0x70, 3);
        wr(p, 0x24, 1);
        wr(p, 0x20, 1);                       /* VERSION_1 */
        wr(p, 0x24, 0);
        wr(p, 0x20, 32);                      /* MAC */
        wr(p, 0x70, 11);
        setup(p, &p->rx, 0);
        setup(p, &p->tx, 1);
        wr(p, 0x70, 15);
        safestrcpy(p->dev.name, j ? "eth1" : "eth0", 8);
        for (int i = 0; i < 6; i++) p->dev.mac[i] = *(volatile u8 *)(p->base + 256 + i);
        p->dev.mtu = 1500;
        p->dev.up = 1;
        p->dev.xmit = send_frame;
        if (netdev_register(&p->dev) < 0) panic("virt netdev");
        rv_hw.gmac[j].irq = j + 1;
        if (rv_gmac_irq_enable(j, 1)) panic("virt irq");
        wr(p, 0x50, 0);
    }
    return 0;
}
/* The test asks for a snapshot under the configuration writer. */
long mod_exit(void)
{
    kprintf("virtio: overlapping input %ld\n", overlap);
    return -EBUSY;
}
