/* virtio.c - virtio over PCI (virtio.h): one queue setup and
 * negotiation for the modern and legacy interfaces. Queues are
 * split virtqueues in side-by-side frames (descriptors and the
 * available ring, a page boundary, the used ring - the legacy
 * layout, which the modern interface also takes once the three
 * addresses are written separately). Polling drivers only: a
 * queue's completion is its used index moving, the interrupt
 * only wakes the CPU (mtrap.c's model). */
#include "../../kernel.h"

#ifdef __x86_64__
#include "virtio.h"

/* ---- PCI configuration (type 1, ports 0xCF8/0xCFC) ---- */

static long pci_addr(long slot, long off)
{
    return (long)0x80000000L + (slot / 32) * 65536 + (slot % 32) * 2048 + (off & 252);
}

static long pci_r32(long slot, long off)
{
    x_outl(0xCF8, pci_addr(slot, off));
    return x_inl(0xCFC) & 0xFFFFFFFFL;
}

static void pci_w32(long slot, long off, long v)
{
    x_outl(0xCF8, pci_addr(slot, off));
    x_outl(0xCFC, v);
}

static long pci_r8(long slot, long off)
{
    return pci_r32(slot, off) >> ((off & 3) * 8) & 255;
}

/* a BAR's base address, and whether it is an I/O bar in *io */
static long bar_base(long slot, long bar, int *io)
{
    long v = pci_r32(slot, 16 + bar * 4);
    *io = (v & 1) != 0;
    if (*io) return v & 0xFFFFFFFCL;
    long base = v & 0xFFFFFFF0L;
    if ((v >> 1 & 3) == 2) base += pci_r32(slot, 16 + (bar + 1) * 4) * 4294967296L;
    return base;
}

/* the kernel's pointer to an MMIO physical address: the top
 * physical gigabyte (the usual PCI hole) through pmap.c's MMIO
 * window at 4 GiB, low addresses through the RAM window */
static char *mmio(long pa)
{
    if (pa >= 0xC0000000L && pa < 0x100000000L) return (char *)(pa + 0x40000000L);
    if (pa >= 0 && pa < RAM_BASE) return P2V(pa);
    return 0;
}

/* ---- MMIO ---- */

static long rd8(char *p) { return *(volatile unsigned char *)p; }
static long rd16(char *p) { return *(volatile unsigned short *)p; }
static long rd32(char *p) { return *(volatile unsigned int *)p; }
static void wr8(char *p, long v) { *(volatile unsigned char *)p = (unsigned char)v; }
static void wr16(char *p, long v) { *(volatile unsigned short *)p = (unsigned short)v; }
static void wr32(char *p, long v) { *(volatile unsigned int *)p = (unsigned int)v; }
static void wr64(char *p, long v) { *(volatile long *)p = v; }

/* the common configuration's fields (byte offsets) */
#define CC_FEAT_SEL 0
#define CC_FEAT 4
#define CC_GFEAT_SEL 8
#define CC_GFEAT 12
#define CC_STATUS 20
#define CC_QSEL 22
#define CC_QSIZE 24
#define CC_QENABLE 28
#define CC_QNOTIFY_OFF 30
#define CC_QDESC 32
#define CC_QDRIVER 40
#define CC_QDEVICE 48

/* the legacy I/O registers */
#define LG_FEAT 0
#define LG_GFEAT 4
#define LG_QPFN 8
#define LG_QSIZE 12
#define LG_QSEL 14
#define LG_QNOTIFY 16
#define LG_STATUS 18
#define LG_ISR 19
#define LG_CONFIG 20

#define ST_ACK 1
#define ST_DRIVER 2
#define ST_OK 4
#define ST_FEATURES_OK 8
#define ST_FAILED 128

/* the vendor capabilities of one kind (cfg_type): their mapped
 * address in *at, the notify multiplier in *mult for the notify
 * capability; 0 = there */
static int cap_find(struct vio *v)
{
    if (!(pci_r32(v->slot, 4) >> 16 & 16)) return -1;     /* no capability list */
    int have_msix = 0;
    for (long at = pci_r8(v->slot, 0x34) & 252, n = 0; at && n < 48; n++) {
        long id = pci_r8(v->slot, at), next = pci_r8(v->slot, at + 1) & 252;
        if (id == 0x11) have_msix = 1;
        if (id == 9) {                          /* a virtio capability */
            long type = pci_r8(v->slot, at + 3), bar = pci_r8(v->slot, at + 4);
            long off = pci_r32(v->slot, at + 8);
            int io;
            long base = bar < 6 ? bar_base(v->slot, bar, &io) : 0;
            char *p = base && !io ? mmio(base + off) : 0;
            if (type == 1 && p) v->common = p;
            else if (type == 2 && p) { v->notify = p; v->mult = pci_r32(v->slot, at + 16); }
            else if (type == 3 && p) v->isr = p;
            else if (type == 4 && p) v->cfg = p;
        }
        at = next;
    }
    /* the legacy device configuration sits at LG_CONFIG: the
     * MSI-X vector fields the old layout puts in front of it are
     * not presented by QEMU's pure-legacy device (checked: with
     * disable-modern its MSI-X capability is there and the
     * capacity is still at 20), and a transitional device is
     * driven through the modern interface above */
    (void)have_msix;
    v->cfg_off = LG_CONFIG;
    return v->common && v->notify ? 0 : -1;
}

/* every device found, for the interrupt lines they share (vio_ack_line) */
static struct vio *found[8];
static int nfound;

static void remember(struct vio *v)
{
    /* The address and data ports of PCI configuration space are
     * shared. IRQ handling without the BKL must not use them. */
    v->line = pci_r8(v->slot, 60);
    for (int i = 0; i < nfound; i++) if (found[i] == v) return;
    if (nfound < 8) found[nfound++] = v;
}

int vio_find(struct vio *v, long legacy_id, long modern_id)
{
    kmemset((char *)v, 0, sizeof *v);
    v->cfg_off = LG_CONFIG;
    /* every bus: on q35 (Proxmox's) the devices may sit behind
     * root ports the firmware numbered; SeaBIOS has assigned
     * the BARs and bus numbers by the time we run */
    for (long bus = 0; bus < 256; bus++)
        for (long dev = 0; dev < 32; dev++) {
            long slot = bus * 32 + dev, id = pci_r32(slot, 0);
            if (id % 65536 != 0x1AF4) continue;
            long did = id / 65536;
            if (did != legacy_id && did != modern_id) continue;
            v->slot = slot;
            pci_w32(slot, 4, pci_r32(slot, 4) | 7);   /* I/O, memory, bus master */
            if (cap_find(v) == 0) { v->modern = 1; remember(v); return 0; }
            int io;
            long bar = bar_base(slot, 0, &io);
            if (io && bar) { v->io = bar; v->modern = 0; remember(v); return 0; }
            /* neither interface usable: keep looking */
            v->common = v->notify = v->isr = v->cfg = 0;
        }
    return -1;
}

static long vstatus(struct vio *v)
{
    return v->modern ? rd8(v->common + CC_STATUS) : x_inb(v->io + LG_STATUS);
}

static void vstatus_set(struct vio *v, long s)
{
    if (v->modern) wr8(v->common + CC_STATUS, s);
    else x_outb(v->io + LG_STATUS, s);
}

void vio_reset(struct vio *v)
{
    vstatus_set(v, 0);
    for (long i = 0; i < 1000000 && vstatus(v); i++) ;
}

long vio_offered(struct vio *v)
{
    if (!v->modern) return x_inl(v->io + LG_FEAT) & 0xFFFFFFFFL;
    wr32(v->common + CC_FEAT_SEL, 0);
    return rd32(v->common + CC_FEAT);
}

int vio_begin(struct vio *v, long want)
{
    vio_reset(v);
    vstatus_set(v, ST_ACK);
    vstatus_set(v, ST_ACK + ST_DRIVER);
    if (v->modern) {
        wr32(v->common + CC_FEAT_SEL, 1);
        long hi = rd32(v->common + CC_FEAT);
        if (!(hi & 1)) { vstatus_set(v, ST_FAILED); return -1; }   /* no VERSION_1 */
        v->feat = vio_offered(v) & want;
        wr32(v->common + CC_GFEAT_SEL, 0);
        wr32(v->common + CC_GFEAT, v->feat);
        wr32(v->common + CC_GFEAT_SEL, 1);
        wr32(v->common + CC_GFEAT, 1);          /* VIRTIO_F_VERSION_1 */
        vstatus_set(v, ST_ACK + ST_DRIVER + ST_FEATURES_OK);
        if (!(vstatus(v) & ST_FEATURES_OK)) return -1;
    } else {
        v->feat = vio_offered(v) & want;
        x_outl(v->io + LG_GFEAT, v->feat);
    }
    return 0;
}

int vio_queue_setup(struct vio *v, struct vioq *q, int idx)
{
    long qsz;
    if (v->modern) {
        wr16(v->common + CC_QSEL, idx);
        qsz = rd16(v->common + CC_QSIZE);
    } else {
        x_outw(v->io + LG_QSEL, idx);
        qsz = x_inw(v->io + LG_QSIZE);
    }
    if (qsz <= 0 || qsz > 1024) return -1;
    long dsz = qsz * 16 + qsz * 2 + 6;
    long npg = (dsz + PAGE - 1) / PAGE + (qsz * 8 + 6 + PAGE - 1) / PAGE;
    char *m = frames_alloc((int)npg);
    if (!m) return -1;
    q->desc = (struct vdesc *)m;
    q->avail = (unsigned short *)(m + qsz * 16);
    q->usedf = (unsigned short *)(m + (dsz + PAGE - 1) / PAGE * PAGE);
    q->qsz = qsz;
    q->last_used = 0;
    q->idx = idx;
    q->notify_off = 0;
    if (v->modern) {
        wr64(v->common + CC_QDESC, V2P((char *)q->desc));
        wr64(v->common + CC_QDRIVER, V2P((char *)q->avail));
        wr64(v->common + CC_QDEVICE, V2P((char *)q->usedf));
        q->notify_off = rd16(v->common + CC_QNOTIFY_OFF);
        wr16(v->common + CC_QENABLE, 1);
    } else
        x_outl(v->io + LG_QPFN, V2P(m) / PAGE);
    return 0;
}

void vio_ready(struct vio *v)
{
    vstatus_set(v, vstatus(v) | ST_OK);
}

void vio_notify(struct vio *v, struct vioq *q)
{
    if (v->modern) wr16(v->notify + q->notify_off * v->mult, q->idx);
    else x_outw(v->io + LG_QNOTIFY, q->idx);
}

void vio_ack(struct vio *v)
{
    if (v->modern) { if (v->isr) rd8(v->isr); }
    else x_inb(v->io + LG_ISR);
}

long vio_cfg_read(struct vio *v, long off, int size)
{
    if (v->modern) {
        if (!v->cfg) return 0;
        if (size == 1) return rd8(v->cfg + off);
        if (size == 2) return rd16(v->cfg + off);
        if (size == 8) return rd32(v->cfg + off) + rd32(v->cfg + off + 4) * 4294967296L;
        return rd32(v->cfg + off);
    }
    long at = v->io + v->cfg_off + off;
    if (size == 1) return x_inb(at);
    if (size == 2) return x_inw(at);
    if (size == 8) return (x_inl(at) & 0xFFFFFFFFL) + (x_inl(at + 4) & 0xFFFFFFFFL) * 4294967296L;
    return x_inl(at) & 0xFFFFFFFFL;
}

void vio_cfg_write32(struct vio *v, long off, long value)
{
    if (!v->modern) x_outl(v->io + v->cfg_off + off, value);
    else if (v->cfg) wr32(v->cfg + off, value);
}

long vio_irq_line(struct vio *v) { return v->line; }

/* Take the interrupt of every device on PIC line `line`. INTx lines
 * are shared and level-triggered: on Proxmox's i440fx the disk and the
 * network card sit on one (IRQ 10). The disk drivers poll and take
 * their own interrupt only when a request is done; if the line's
 * handler read the network card's status alone, the disk's completion
 * would hold the line up and the handler would run again at once,
 * forever, on the CPU that has to finish the request. Reading a
 * device's status only lowers its interrupt; the drivers find their
 * work in the used rings. */
void vio_ack_line(long line)
{
    for (int i = 0; i < nfound; i++)
        if (vio_irq_line(found[i]) == line) vio_ack(found[i]);
}

#endif
