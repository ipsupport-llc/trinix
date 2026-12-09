/* xHCI host controller: rings, commands and control/interrupt transfers.
 * USB device and hub enumeration is in usb.c; the HID report decoders
 * are in usbkbd.c and usbmouse.c. Synchronous enumeration happens at
 * boot; in operation the event ring is polled from the kernel tick. */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "board.h"
#include "dma.h"
#include "usb.h"

/* capability registers */
#define CAP_HCSP1  0x04
#define CAP_HCSP2  0x08
#define CAP_HCCP1  0x10
#define CAP_DBOFF  0x14
#define CAP_RTSOFF 0x18

/* operational registers, from BASE + CAPLENGTH */
#define OP_USBCMD  0x00
#define OP_USBSTS  0x04
#define OP_DNCTRL  0x14
#define OP_CRCR    0x18
#define OP_DCBAAP  0x30
#define OP_CONFIG  0x38
#define OP_PORTSC0 0x400
#define CMD_RUN    1U
#define CMD_RESET  2U
#define CMD_INTE   4U                   /* USBCMD: interrupter interrupts on */
#define STS_EINT   8U                   /* USBSTS: an event interrupt (W1C) */
#define IMAN_IP    1U
#define IMAN_IE    2U
#define STS_HCH    1U
#define STS_CNR    (1U << 11)

/* runtime registers, from BASE + RTSOFF; interrupter 0 at +0x20 */
#define RT_IMAN    0x20
#define RT_IMOD    0x24
#define RT_ERSTSZ  0x28
#define RT_ERSTBA  0x30
#define RT_ERDP    0x38
#define ERDP_EHB   8U

/* PORTSC bits */
#define PORT_CCS   1U
#define PORT_UNSAFE (2U | 6U | 0x10U | (1U << 16) | (0x7fU << 17) | (3U << 28) | (1U << 31))
#define PORT_PED   2U
#define PORT_PR    (1U << 4)
#define PORT_PP    (1U << 9)
#define PORT_PRC   (1U << 21)

/* TRB types and control bits */
#define TRB_NORMAL  1U
#define TRB_SETUP   2U
#define TRB_DATA    3U
#define TRB_STATUS  4U
#define TRB_LINK    6U
#define TRB_ENABLE_SLOT 9U
#define TRB_DISABLE_SLOT 10U
#define TRB_ADDRESS 11U
#define TRB_CONFIG_EP 12U
#define TRB_EVALUATE 13U
#define TRB_RESET_EP 14U
#define TRB_SET_DEQ 16U
#define TRB_CMD_COMPLETION 33U
#define TRB_TYPE(x) ((x) << 10)
#define TRB_CYCLE  1U
#define TRB_TC     2U
#define TRB_ISP    (1U << 2)
#define TRB_IOC    (1U << 5)
#define TRB_IDT    (1U << 6)
#define TRB_DIR_IN (1U << 16)
#define TRB_TRT_OUT (2U << 16)
#define TRB_TRT_IN  (3U << 16)
#define COMP_SUCCESS 1U
#define COMP_SHORT   13U
#define COMP_STALL   6U

/* a device's page: the output context, then the control ring, the
 * first HID interface's interrupt ring, the report buffers on cache-line
 * boundaries, the second HID interface's ring */
#define DEV_CTLRING  2048
#define DEV_INTRING  2560
#define DEV_REPORT   3072
#define DEV_REPORT2  3136
#define DEV_INTRING2 3584

static long capbase, opbase, rtbase, dbbase;
static unsigned char *ringmem, *inputmem, *datamem, *scratchmem;
static struct xhci_ring cmdring;
static struct xhci_trb *events;
static unsigned char *dcbaa, *erst, *input, *ctrldata;
static int context_size, max_ports, max_slots;
static int evt_deq, evt_ccs = 1;
/* the command ring's one command in flight: its completion and a flag
 * to sleep on; cmd_busy serializes the callers */
static unsigned int cmd_status, cmd_control;
static unsigned char cmd_done, cmd_busy;
static struct usb_device *slot_dev[XHCI_MAX_SLOT + 1];   /* the device in each slot */
static unsigned int port_changes;                    /* root ports with a status change event */
static int usb_active, report_ready;
int usb_irq = -1;                       /* the PLIC interrupt, -1: the tick polls */

static unsigned int read32(long addr) { return rv_mmio_read(addr); }
static void write32(long addr, unsigned int v) { rv_mmio_write(addr, v); }
static unsigned int capr(int off) { return read32(capbase + off); }
static unsigned int opr(int off) { return read32(opbase + off); }
static void opw(int off, unsigned int v) { write32(opbase + off, v); }
static unsigned int rtr(int off) { return read32(rtbase + off); }
static void rtw(int off, unsigned int v) { write32(rtbase + off, v); }

static void write64(long addr, unsigned long v)
{
    write32(addr, (unsigned int)v);
    write32(addr + 4, (unsigned int)(v >> 32));
}

static unsigned long phys_of(const void *p) { return (unsigned long)p; }

static void put64(unsigned char *p, unsigned long v)
{
    *(volatile unsigned int *)p = (unsigned int)v;
    *(volatile unsigned int *)(p + 4) = (unsigned int)(v >> 32);
}

static void dma_sync(void *p, long len) { rv_dma_sync((unsigned long)p, len); }

static unsigned int portsc(int port)
{
    return opr(OP_PORTSC0 + (port - 1) * 0x10);
}

static void portsc_write(int port, unsigned int v)
{
    opw(OP_PORTSC0 + (port - 1) * 0x10, v);
}

/* A one-segment ring. The Link TRB's cycle bit starts opposite the
 * producer state and is flipped when the producer passes it (xHCI 4.9). */
static void ring_init(struct xhci_ring *r, void *mem, unsigned long phys)
{
    kmemset(mem, 0, XHCI_RING * (long)sizeof(struct xhci_trb));
    r->trb = mem;
    r->phys = phys;
    r->enq = 0;
    r->pcs = 1;
    struct xhci_trb *link = &r->trb[XHCI_RING - 1];
    link->p0 = (unsigned int)phys;
    link->p1 = (unsigned int)(phys >> 32);
    link->control = TRB_TYPE(TRB_LINK) | TRB_TC;
    dma_sync(mem, XHCI_RING * (long)sizeof(struct xhci_trb));
}

static struct xhci_trb *ring_next(struct xhci_ring *r) { return &r->trb[r->enq]; }

/* Publishing order matters: the work TRB is already complete when the
 * doorbell rings. Passing the Link TRB publishes its new cycle first. */
static void ring_commit(struct xhci_ring *r)
{
    dma_sync(&r->trb[r->enq], sizeof(struct xhci_trb));
    r->enq++;
    if (r->enq != XHCI_RING - 1) return;
    struct xhci_trb *link = &r->trb[XHCI_RING - 1];
    link->control ^= TRB_CYCLE;
    dma_sync(link, sizeof(struct xhci_trb));
    r->pcs ^= 1;
    r->enq = 0;
}

static void doorbell(int slot, int target)
{
    write32(dbbase + slot * 4, (unsigned int)target);
}

static void erdp_update(void)
{
    unsigned long at = phys_of(events) + evt_deq * sizeof(struct xhci_trb);
    write64(rtbase + RT_ERDP, at | ERDP_EHB);
}

static void hid_queue(struct usb_device *d, struct usb_hid *h)
{
    struct xhci_trb *t = ring_next(&h->ring);
    t->p0 = (unsigned int)phys_of(h->report);
    t->p1 = (unsigned int)(phys_of(h->report) >> 32);
    t->status = (unsigned int)h->len;
    t->control = TRB_TYPE(TRB_NORMAL) | TRB_ISP | TRB_IOC | (unsigned int)h->ring.pcs;
    ring_commit(&h->ring);
    doorbell(d->slot, h->dci);
}

/* a HID interface's interrupt transfer completed: its report, then the next */
static void report_done(struct usb_device *d, struct usb_hid *h, unsigned int status)
{
    unsigned int code = status >> 24;
    if (code == COMP_SUCCESS || code == COMP_SHORT) {
        int got = h->len - (int)(status & 0xffffffU);
        if (got < 0 || got > h->len) got = 0;
        dma_sync(h->report, h->len);
        if (h->kind == HID_KEYBOARD) usb_kbd_report(h, got);
        else usb_mouse_report(h, got);
        report_ready = 1;
    } else {
        /* an unplugged device ends its transfer with an error before the
         * hotplug poll detaches it: say so once, and wait for that */
        if (!h->err++) kprintf("%s: %s: interrupt transfer completion %d\n",
                               h->kind == HID_KEYBOARD ? "usbkbd" : "usbmouse", d->path, (int)code);
        if (h->kind == HID_KEYBOARD) usb_kbd_gone();   /* no key stays held */
        return;
    }
    hid_queue(d, h);
}

static void xhci_poll_events(void)
{
    if (!events) return;
    int consumed = 0;
    dma_sync(events, XHCI_RING * (long)sizeof(struct xhci_trb));
    while ((events[evt_deq].control & TRB_CYCLE) == (unsigned int)evt_ccs) {
        consumed++;
        unsigned int status = events[evt_deq].status;
        unsigned int control = events[evt_deq].control;
        unsigned int type = (control >> 10) & 0x3f;
        if (type == TRB_CMD_COMPLETION) {
            cmd_status = status;
            cmd_control = control;
            cmd_done = 1;
            wakeup((long)&cmd_done);
        } else if (type == 32) {                              /* transfer event */
            int slot = (int)((control >> 24) & 0xff), dci = (int)((control >> 16) & 0x1f);
            struct usb_device *d = slot >= 1 && slot <= XHCI_MAX_SLOT ? slot_dev[slot] : 0;
            struct usb_hid *h = 0;
            for (int i = 0; d && usb_active && i < d->nhid; i++)
                if (d->hid[i].active && d->hid[i].dci == dci) h = &d->hid[i];
            if (h) report_done(d, h, status);
            else if (d) {
                d->ep_status[dci] = status;
                d->ep_done[dci] = 1;
                wakeup((long)&d->ep_done[dci]);
            }
        } else if (type == 34) {                              /* port status change */
            int port = (int)((events[evt_deq].p0 >> 24) & 0xff);
            if (port >= 1 && port < 32) port_changes |= 1U << port;
            wakeup((long)&port_changes);
        }
        evt_deq++;
        if (evt_deq == XHCI_RING) {
            evt_deq = 0;
            evt_ccs ^= 1;
        }
        dma_sync(events, XHCI_RING * (long)sizeof(struct xhci_trb));
    }
    if (consumed) erdp_update();
}

/* the controller's interrupt (board.c, on the hart kernel.irq.usb names): acknowledge it, take
 * the events (which wake the threads waiting for them); 1 when a
 * keyboard gave input */
int rv_usb_irq(void)
{
    opw(OP_USBSTS, STS_EINT);
    rtw(RT_IMAN, IMAN_IP | IMAN_IE);
    rv_pci_intx_ack();
    xhci_poll_events();
    int ready = report_ready;
    report_ready = 0;
    return ready && usb_hid_flush();
}

/* hart 0's tick: events, typematic repeat, then what the keyboards and
 * mice gave goes to the screen's terminal or the console; 1 when the
 * console has input */
int rv_usb_tick(void)
{
    xhci_poll_events();                /* also with no keyboard: port events must not fill the ring */
    usb_kbd_tick(arch_clock_ms());
    report_ready = 0;
    return usb_hid_flush();
}

/* Both wait loops are bounded and only used during synchronous boot
 * enumeration. Events of other kinds are consumed by the same poll. */
/* Wait for flag to be set by the event dispatch: sleep (a thread; hart
 * 0's tick polls the event ring, and the controller's interrupt) or, at
 * boot, poll. 0, or -1 after ms. */
static int wait_flag(unsigned char *flag, long ms)
{
    long end = arch_clock_ms() + ms;
    for (;;) {
        xhci_poll_events();
        if (*flag) { *flag = 0; return 0; }
        if (arch_clock_ms() >= end) return -1;
        if (can_sleep()) ksleep_until((long)flag, end);
    }
}

static int wait_command(long ms)
{
    if (wait_flag(&cmd_done, ms) < 0) return -1;
    return (int)(cmd_status >> 24);
}

/* the endpoint's next completion code, its status word in *status */
static int wait_transfer(struct usb_device *d, int dci, long ms)
{
    if (wait_flag(&d->ep_done[dci], ms) < 0) return -1;
    return (int)(d->ep_status[dci] >> 24);
}

static void cmd_lock(void)
{
    while (cmd_busy && can_sleep()) ksleep((long)&cmd_busy);
    cmd_busy = 1;
    cmd_done = 0;
}

static void cmd_unlock(void)
{
    cmd_busy = 0;
    wakeup((long)&cmd_busy);
}

static int command(int type, unsigned long param, int slot)
{
    cmd_lock();
    struct xhci_trb *t = ring_next(&cmdring);
    t->p0 = (unsigned int)param;
    t->p1 = (unsigned int)(param >> 32);
    t->status = 0;
    t->control = TRB_TYPE((unsigned int)type) | ((unsigned int)slot << 24) |
                 (unsigned int)cmdring.pcs;
    ring_commit(&cmdring);
    doorbell(0, 0);
    int code = wait_command(500);
    cmd_unlock();
    return code;
}

static int wait_op_bits(int off, unsigned int mask, unsigned int want, long ms)
{
    long end = arch_clock_ms() + ms;
    while ((opr(off) & mask) != want) {
        if (arch_clock_ms() >= end) return -1;
    }
    return 0;
}

static unsigned int *ctx_at(int index)
{
    return (unsigned int *)(input + index * context_size);
}

/* Fill the input context for one command. ep_dci 0 updates only the
 * slot context. The route string, root port, speed and TT fields are
 * topology state in the device structure; the hub fields join them once
 * the hub descriptor has been read. */
static void input_init(struct usb_device *d, unsigned int add, int entries, int ep_dci,
                       unsigned long ep_ring, int ep_type, int interval, int max_packet)
{
    kmemset((char *)input, 0, PAGE);
    unsigned int *ic = ctx_at(0), *slot = ctx_at(1), *ep = ctx_at(ep_dci + 1);
    ic[1] = add;
    slot[0] = (d->route & 0xfffffU) | ((unsigned int)d->speed << 20) |
              (((unsigned int)(d->hub ? d->mtt : d->tt_mtt)) << 25) | ((unsigned int)d->hub << 26) |
              ((unsigned int)entries << 27);
    slot[1] = ((unsigned int)d->root_port << 16) | ((unsigned int)d->hub_ports << 24);
    slot[2] = (unsigned int)d->tt_slot | ((unsigned int)d->tt_port << 8) |
              ((unsigned int)d->hub_ttt << 16);
    if (ep_dci) {
        ep[0] = (unsigned int)interval << 16;
        ep[1] = (3U << 1) | ((unsigned int)ep_type << 3) | ((unsigned int)max_packet << 16);
        ep[2] = (unsigned int)ep_ring | 1U;
        ep[3] = (unsigned int)(ep_ring >> 32);
        ep[4] = ep_type == 4 ? 8U : (unsigned int)max_packet;
        if (ep_type == 3 || ep_type == 7) ep[4] |= (unsigned int)max_packet << 16;
    }
    dma_sync(input, PAGE);
}

/* One USB control transfer on endpoint zero. The data stage uses the
 * contiguous control buffer; return received bytes, or -1 on an error. */
int xhci_control(struct usb_device *d, int bmreq, int req, int value, int index,
                 unsigned char *data, int len)
{
    int in = (bmreq & 0x80) != 0;
    struct xhci_trb *t = ring_next(&d->ctl);
    t->p0 = (unsigned int)bmreq | ((unsigned int)req << 8) | ((unsigned int)value << 16);
    t->p1 = (unsigned int)index | ((unsigned int)len << 16);
    t->status = 8;
    t->control = TRB_TYPE(TRB_SETUP) | TRB_IDT | (unsigned int)d->ctl.pcs;
    if (len) t->control |= in ? TRB_TRT_IN : TRB_TRT_OUT;
    ring_commit(&d->ctl);

    if (len) {
        if (!in) {
            kmemcpy((char *)ctrldata, (char *)data, len);
            dma_sync(ctrldata, len);
        }
        t = ring_next(&d->ctl);
        t->p0 = (unsigned int)phys_of(ctrldata);
        t->p1 = (unsigned int)(phys_of(ctrldata) >> 32);
        t->status = (unsigned int)len;
        t->control = TRB_TYPE(TRB_DATA) | (in ? TRB_DIR_IN : 0) | (unsigned int)d->ctl.pcs;
        ring_commit(&d->ctl);
    }

    t = ring_next(&d->ctl);
    t->p0 = t->p1 = 0;
    t->status = 0;
    t->control = TRB_TYPE(TRB_STATUS) | TRB_IOC | (len && in ? 0 : TRB_DIR_IN) |
                 (unsigned int)d->ctl.pcs;
    ring_commit(&d->ctl);
    doorbell(d->slot, 1);

    int code = wait_transfer(d, 1, 1000);
    if (code != COMP_SUCCESS && code != COMP_SHORT) return -1;
    if (len && in) {
        int got = len - (int)(d->ep_status[1] & 0xffffffU);
        if (got < 0 || got > len) return -1;
        dma_sync(ctrldata, len);
        kmemcpy((char *)data, (char *)ctrldata, got);
        return got;
    }
    return len;
}

int xhci_device_open(struct usb_device *d)
{
    d->mem = (unsigned char *)frames_alloc(1);
    if (!d->mem) return -ENOMEM;
    ring_init(&d->ctl, d->mem + DEV_CTLRING, phys_of(d->mem + DEV_CTLRING));
    int cc = command(TRB_ENABLE_SLOT, 0, 0);
    if (cc != COMP_SUCCESS) return -EIO;
    d->slot = (int)(cmd_control >> 24);
    if (!d->slot || d->slot > max_slots) return -EIO;
    slot_dev[d->slot] = d;
    put64(dcbaa + d->slot * 8, phys_of(d->mem));
    dma_sync(dcbaa, (XHCI_MAX_SLOT + 1) * 8);
    return 0;
}

int xhci_address_device(struct usb_device *d)
{
    int mps = usb_ep0_initial(d->speed);
    input_init(d, (1U << 0) | (1U << 1), 1, 1, d->ctl.phys, 4, 0, mps);
    return command(TRB_ADDRESS, phys_of(input), d->slot) == COMP_SUCCESS ? 0 : -1;
}

int xhci_ep0_maxpacket(struct usb_device *d, int max_packet)
{
    input_init(d, 1U << 1, 1, 1, d->ctl.phys, 4, 0, max_packet);
    /* EP0 has already transferred the first eight descriptor bytes. As
     * Linux does, evaluate it at the ring's present enqueue position,
     * not back at its first TRB. */
    unsigned long dq = d->ctl.phys + d->ctl.enq * (unsigned long)sizeof(struct xhci_trb);
    unsigned int *ep = ctx_at(2);
    ep[2] = (unsigned int)dq | (unsigned int)d->ctl.pcs;
    ep[3] = (unsigned int)(dq >> 32);
    dma_sync(input, PAGE);
    return command(TRB_EVALUATE, phys_of(input), d->slot) == COMP_SUCCESS ? 0 : -1;
}

/* Hub, Number of Ports, TTT and MTT are Configure Endpoint slot fields
 * in xHCI 0.96 and later; no endpoint is added for the polled hub. */
int xhci_update_hub(struct usb_device *d)
{
    input_init(d, 1U << 0, 1, 0, 0, 0, 0, 0);
    return command(TRB_CONFIG_EP, phys_of(input), d->slot) == COMP_SUCCESS ? 0 : -1;
}

/* a HID interface's interrupt IN endpoint: the first one's ring and
 * report go at DEV_INTRING and DEV_REPORT, the second one's after them;
 * the slot's context entries cover the highest endpoint configured */
int xhci_config_interrupt(struct usb_device *d, struct usb_hid *h, int interval)
{
    int second = h != &d->hid[0], entries = 0;
    h->dci = h->ep * 2 + 1;
    h->len = h->mps < 64 ? h->mps : 64;           /* the report buffers are 64 bytes apart */
    h->report = d->mem + (second ? DEV_REPORT2 : DEV_REPORT);
    unsigned char *ring = d->mem + (second ? DEV_INTRING2 : DEV_INTRING);
    ring_init(&h->ring, ring, phys_of(ring));
    for (int i = 0; i < d->nhid; i++)
        if ((&d->hid[i] == h || d->hid[i].dci) && d->hid[i].ep * 2 + 1 > entries) entries = d->hid[i].ep * 2 + 1;
    input_init(d, (1U << 0) | (1U << h->dci), entries, h->dci, h->ring.phys, 7, interval, h->mps);
    return command(TRB_CONFIG_EP, phys_of(input), d->slot) == COMP_SUCCESS ? 0 : -1;
}

/* A bulk endpoint pair (mass storage, Ethernet): rings in a page of
 * their own, IN at 0 and OUT at 512; the data goes through d->bulkbuf, a
 * page, so one transfer moves at most a page. */
static void ep_bulk(int dci, unsigned long ring, int max_packet)
{
    unsigned int *ep = ctx_at(dci + 1);
    int type = dci & 1 ? 6 : 2;                 /* odd DCI: IN */
    ep[0] = 0;
    ep[1] = (3U << 1) | ((unsigned int)type << 3) | ((unsigned int)max_packet << 16);
    ep[2] = (unsigned int)ring | 1U;
    ep[3] = (unsigned int)(ring >> 32);
    ep[4] = 1024;                               /* average TRB length */
}

int xhci_config_bulk(struct usb_device *d, int in_dci, int in_mps, int out_dci, int out_mps)
{
    if (!d->bulkmem) {
        d->bulkmem = (unsigned char *)frames_alloc(1);
        d->bulkbuf = (unsigned char *)frames_alloc(1);
        if (!d->bulkmem || !d->bulkbuf) return -ENOMEM;
    }
    d->bulk_in = in_dci;
    d->bulk_out = out_dci;
    ring_init(&d->bin, d->bulkmem, phys_of(d->bulkmem));
    ring_init(&d->bout, d->bulkmem + 512, phys_of(d->bulkmem + 512));
    int top = in_dci > out_dci ? in_dci : out_dci;
    input_init(d, (1U << 0) | (1U << in_dci) | (1U << out_dci), top, 0, 0, 0, 0, 0);
    ep_bulk(in_dci, d->bin.phys, in_mps);
    ep_bulk(out_dci, d->bout.phys, out_mps);
    dma_sync(input, PAGE);
    return command(TRB_CONFIG_EP, phys_of(input), d->slot) == COMP_SUCCESS ? 0 : -1;
}

/* A halted endpoint (a STALL, a transaction error) back to running:
 * Reset Endpoint, then its ring again from the start (Set TR Dequeue
 * Pointer, cycle 1). The class driver clears the device's side
 * (CLEAR_FEATURE ENDPOINT_HALT). */
static int command_ep(int type, unsigned long param, int slot, int dci)
{
    cmd_lock();
    struct xhci_trb *t = ring_next(&cmdring);
    t->p0 = (unsigned int)param;
    t->p1 = (unsigned int)(param >> 32);
    t->status = 0;
    t->control = TRB_TYPE((unsigned int)type) | ((unsigned int)slot << 24) |
                 ((unsigned int)dci << 16) | (unsigned int)cmdring.pcs;
    ring_commit(&cmdring);
    doorbell(0, 0);
    int code = wait_command(1000);
    cmd_unlock();
    return code;
}

int xhci_reset_bulk(struct usb_device *d, int dci)
{
    struct xhci_ring *r = dci == d->bulk_in ? &d->bin : &d->bout;
    if (command_ep(TRB_RESET_EP, 0, d->slot, dci) != COMP_SUCCESS) return -1;
    ring_init(r, r->trb, r->phys);
    return command_ep(TRB_SET_DEQ, r->phys | 1, d->slot, dci) == COMP_SUCCESS ? 0 : -1;
}

/* One bulk transfer of len bytes (at most a page) on endpoint dci:
 * the bytes moved, or -1 (-2: the endpoint stalled, and was reset). */
int xhci_bulk(struct usb_device *d, int dci, unsigned char *data, int len, long ms)
{
    int in = dci & 1;
    struct xhci_ring *r = in ? &d->bin : &d->bout;
    if (len < 0 || len > PAGE) return -1;
    if (!in && len) kmemcpy((char *)d->bulkbuf, (char *)data, len);
    dma_sync(d->bulkbuf, len ? len : 1);
    struct xhci_trb *t = ring_next(r);
    t->p0 = (unsigned int)phys_of(d->bulkbuf);
    t->p1 = (unsigned int)(phys_of(d->bulkbuf) >> 32);
    t->status = (unsigned int)len;
    t->control = TRB_TYPE(TRB_NORMAL) | TRB_ISP | TRB_IOC | (unsigned int)r->pcs;
    ring_commit(r);
    doorbell(d->slot, dci);
    int code = wait_transfer(d, dci, ms);
    if (code == (int)COMP_STALL) { xhci_reset_bulk(d, dci); return -2; }
    if (code != COMP_SUCCESS && code != COMP_SHORT) return -1;
    int got = len - (int)(d->ep_status[dci] & 0xffffffU);
    if (got < 0 || got > len) return -1;
    if (in && got) {
        dma_sync(d->bulkbuf, got);
        kmemcpy((char *)data, (char *)d->bulkbuf, got);
    }
    return got;
}

void xhci_interrupt_start(struct usb_device *d, struct usb_hid *h)
{
    h->active = 1;
    usb_active = 1;
    hid_queue(d, h);
}

static int allocate_memory(void)
{
    ringmem = (unsigned char *)frames_alloc(1);
    inputmem = (unsigned char *)frames_alloc(1);
    datamem = (unsigned char *)frames_alloc(1);
    if (!ringmem || !inputmem || !datamem) return -ENOMEM;
    events = (struct xhci_trb *)(ringmem + 1024);
    erst = ringmem + 2048;
    dcbaa = ringmem + 3072;
    input = inputmem;
    ctrldata = datamem;
    return 0;
}

static int setup_rings(void)
{
    ring_init(&cmdring, ringmem, phys_of(ringmem));
    unsigned long evt = phys_of(events), table = phys_of(erst);
    put64(erst, evt);
    put64(erst + 8, XHCI_RING);
    dma_sync(erst, 16);
    write64(opbase + OP_DCBAAP, phys_of(dcbaa));
    write64(opbase + OP_CRCR, phys_of(ringmem) | 1U);
    rtw(RT_ERSTSZ, 1);
    write64(rtbase + RT_ERDP, evt);
    write64(rtbase + RT_ERSTBA, table);
    rtw(RT_IMOD, 0);
    rtw(RT_IMAN, 0);
    opw(OP_CONFIG, (unsigned int)max_slots);
    return 0;
}

static int reset_controller(void)
{
    opw(OP_USBCMD, 0);
    if (wait_op_bits(OP_USBSTS, STS_HCH, STS_HCH, 500) < 0) return -1;
    opw(OP_USBCMD, CMD_RESET);
    if (wait_op_bits(OP_USBCMD, CMD_RESET, 0, 1000) < 0) return -1;
    if (wait_op_bits(OP_USBSTS, STS_CNR, 0, 1000) < 0) return -1;
    return 0;
}

static void portsc_safe(int port, unsigned int set)
{
    unsigned int v = portsc(port) & ~PORT_UNSAFE;
    portsc_write(port, v | set);
}

int xhci_reset_port(int port)
{
    if (!(portsc(port) & PORT_PP)) {
        portsc_safe(port, PORT_PP);
        long powered = arch_clock_ms() + 20;
        while (arch_clock_ms() < powered) if (can_sleep()) ksleep_until((long)&port_changes + 1, powered);
    }
    portsc_safe(port, PORT_PR);
    long end = arch_clock_ms() + 500;
    while (portsc(port) & PORT_PR) {
        if (arch_clock_ms() >= end) return -1;
        if (can_sleep()) ksleep_until((long)&port_changes + 1, arch_clock_ms() + 10);
    }
    portsc_safe(port, PORT_PRC);
    end = arch_clock_ms() + 500;
    while (!(portsc(port) & PORT_PED)) {
        if (arch_clock_ms() >= end) return -1;
        if (can_sleep()) ksleep_until((long)&port_changes + 1, arch_clock_ms() + 10);
    }
    return 0;
}

int xhci_port_count(void) { return max_ports; }
unsigned int xhci_port_status(int port) { return portsc(port); }
long xhci_port_chan(void) { return (long)&port_changes; }

/* PORTSC, with its change bits (connect, enable, warm reset, over-
 * current, link state, config error) cleared: the hotplug poll's view */
#define PORT_CHANGES ((1U << 17) | (1U << 18) | (1U << 19) | (1U << 20) | (1U << 22) | (1U << 23))
unsigned int xhci_port_take_changes(int port)
{
    unsigned int v = portsc(port);
    if (v & PORT_CHANGES) portsc_safe(port, v & PORT_CHANGES);
    return v;
}

/* a device that is gone: its slot disabled, its memory back */
void xhci_device_close(struct usb_device *d)
{
    if (d->slot) {
        command(TRB_DISABLE_SLOT, 0, d->slot);
        slot_dev[d->slot] = 0;
        put64(dcbaa + d->slot * 8, 0);
        dma_sync(dcbaa, (XHCI_MAX_SLOT + 1) * 8);
    }
    if (d->mem) frames_release(d->mem, 1);
    if (d->bulkmem) frames_release(d->bulkmem, 1);
    if (d->bulkbuf) frames_release(d->bulkbuf, 1);
    d->mem = d->bulkmem = d->bulkbuf = 0;
    d->slot = 0;
}

int xhci_controller(long mmio)
{
    capbase = rv_pci_mmio_map(mmio, 65536);
    if (!capbase) return -ENOMEM;
    int caplen = (int)(capr(0) & 0xff);
    int version = (int)((capr(0) >> 16) & 0xffff);
    unsigned int hcsp1 = capr(CAP_HCSP1);
    kprintf("xhci: caplength %x, hcsparams1 %x, version %x.%02x\n",
            caplen, (int)hcsp1, version >> 8, version & 0xff);
    if (!caplen || caplen > 0x100 || version < 0x100 || version == 0xffff) return -EIO;
    opbase = capbase + caplen;
    dbbase = capbase + (capr(CAP_DBOFF) & ~3U);
    rtbase = capbase + (capr(CAP_RTSOFF) & ~0x1fU);
    max_slots = hcsp1 & 0xff;
    max_ports = (int)(hcsp1 >> 24);
    context_size = capr(CAP_HCCP1) & 4 ? 64 : 32;
    if (!max_slots || !max_ports) return -ENODEV;
    if (max_slots > XHCI_MAX_SLOT) max_slots = XHCI_MAX_SLOT;
    kprintf("xhci: %d slots, %d ports\n", max_slots, max_ports);
    if (reset_controller() < 0) { kprintf("xhci: reset failed, usbsts %x usbcmd %x\n", opr(OP_USBSTS), opr(OP_USBCMD)); return -EIO; }
    if (allocate_memory() < 0) { kprintf("xhci: no memory for the rings\n"); return -EIO; }

    /* Max Scratchpad Buffers: Hi in bits 25:21, Lo in bits 31:27 */
    int scratchpads = (int)(((capr(CAP_HCSP2) >> 21) & 0x1f) << 5) |
                      (int)(capr(CAP_HCSP2) >> 27);
    if (scratchpads) {
        kprintf("xhci: %d scratchpad buffers\n", scratchpads);
        if (scratchpads > 64) return -ENODEV;
        scratchmem = (unsigned char *)frames_alloc(scratchpads + 1);
        if (!scratchmem) return -ENOMEM;
        for (int i = 0; i < scratchpads; i++) put64(scratchmem + i * 8, phys_of(scratchmem + PAGE + i * PAGE));
        dma_sync(scratchmem, PAGE);
        put64(dcbaa, phys_of(scratchmem));
    }

    setup_rings();
    kprintf("xhci: rings at dcbaa %lx cmd %lx events %lx\n", (long)phys_of(dcbaa), (long)cmdring.phys, (long)phys_of(events));
    usb_irq = rv_pci_xhci_irq();
    if (usb_irq > 0 && rv_pci_irq_enable(usb_irq) == 0) {
        rtw(RT_IMOD, 160);                       /* 40 us between interrupts at most */
        rtw(RT_IMAN, IMAN_IP | IMAN_IE);
        opw(OP_USBCMD, CMD_RUN | CMD_INTE);
        kprintf("xhci: interrupts on PLIC %d\n", usb_irq);
    } else {
        usb_irq = -1;
        opw(OP_USBCMD, CMD_RUN);
        kprintf("xhci: no interrupt line: the tick polls the events\n");
    }
    if (wait_op_bits(OP_USBSTS, STS_HCH, 0, 500) < 0) { kprintf("xhci: did not start, usbsts %x\n", opr(OP_USBSTS)); return -EIO; }
    for (int p = 1; p <= max_ports; p++) kprintf("xhci: port %d portsc %x\n", p, portsc(p));
    return 0;
}

#endif
