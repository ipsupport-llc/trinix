/* USB device enumeration behind xHCI: descriptors, hubs, HID boot
 * keyboards and mice, mass storage. Enumeration is synchronous and
 * depth-first at boot; usbd attaches and detaches devices later. */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "board.h"
#include "usb.h"

#define USB_REQ_GET_DESCRIPTOR 6
#define USB_REQ_SET_CONFIGURATION 9
#define USB_REQ_SET_INTERFACE 11
#define USB_REQ_SET_FEATURE 3
#define USB_REQ_CLEAR_FEATURE 1
#define USB_REQ_GET_STATUS 0

#define HUB_DT_HUB 0x29
#define HUB_PORT_CONNECTION 0x0001
#define HUB_PORT_ENABLE     0x0002
#define HUB_PORT_RESET      0x0010
#define HUB_PORT_LOW_SPEED  0x0200
#define HUB_PORT_HIGH_SPEED 0x0400
#define HUB_CHANGE_RESET    0x0010
#define HUB_FEATURE_RESET   4
#define HUB_FEATURE_POWER   8
#define HUB_FEATURE_C_CONNECTION 16
#define HUB_FEATURE_C_RESET 20

#define USB_HUB_DEPTH 3

struct usb_device usb_devices[USB_MAX_DEV];
static unsigned char desc[USB_BUF], sdesc[256];
static int usb_count;

int usb_ep0_initial(int speed)
{
    return speed == USB_SPEED_LOW ? 8 : speed >= USB_SPEED_SUPER ? 512 : 64;
}

static unsigned int rd16(const unsigned char *p) { return (unsigned int)p[0] | ((unsigned int)p[1] << 8); }

/* A pause: sleep (a thread: usbd, a system call) or, at boot, spin. */
static void wait_ms(long ms)
{
    long end = arch_clock_ms() + ms;
    while (arch_clock_ms() < end)
        if (can_sleep()) ksleep_until((long)&usb_devices[0].used + 1, end);
}

/* The USB stack's lock: one thread at a time drives the controller's
 * command ring, the control buffer, the input context and enumeration
 * (usbd, a stick's I/O), since all of them now sleep while they wait.
 * Event dispatch (hart 0's tick, the interrupt on its hart) runs under the
 * big kernel lock like all kernel code, and takes none of its own. */
static struct proc *usb_owner;
static int usb_depth;

void usb_lock(void)
{
    if (usb_owner && usb_owner == cur) { usb_depth++; return; }
    while (usb_owner && can_sleep()) ksleep((long)&usb_owner);
    usb_owner = cur;
    usb_depth = 1;
}

void usb_unlock(void)
{
    if (usb_owner != cur || --usb_depth > 0) return;
    usb_owner = 0;
    wakeup((long)&usb_owner);
}

/* The HID boot interfaces (class 3, subclass 1: protocol 1 a keyboard,
 * 2 a mouse) and their interrupt IN endpoints in a configuration
 * descriptor's linear list, into d->hid; the configuration's value.
 * Finding none is not an error: hubs and other devices are enumerated
 * too. */
static int parse_config(struct usb_device *d, unsigned char *c, int total)
{
    int pos = 0;
    struct usb_hid *cur = 0;
    d->nhid = 0;
    while (pos + 2 <= total) {
        int len = c[pos], type = c[pos + 1];
        if (len < 2 || pos + len > total) break;
        if (type == 4 && len >= 9) {
            cur = 0;
            int proto = c[pos + 7];
            if (c[pos + 5] == 3 && c[pos + 6] == 1 && (proto == HID_KEYBOARD || proto == HID_MOUSE) &&
                d->nhid < USB_HID_MAX) {
                cur = &d->hid[d->nhid];
                kmemset((char *)cur, 0, sizeof *cur);
                cur->kind = proto;
                cur->iface = c[pos + 2];
                cur->leds_sent = -1;
            }
        } else if (type == 0x21 && len >= 9 && cur) {      /* the HID descriptor: the report descriptor's length */
            for (int k = 0; k < c[pos + 5] && 6 + 3 * k + 2 < len; k++)
                if (c[pos + 6 + 3 * k] == 0x22) cur->rdesc_len = (int)rd16(c + pos + 7 + 3 * k);
        } else if (type == 5 && len >= 7 && cur && !cur->ep && (c[pos + 2] & 0x80) && (c[pos + 3] & 3) == 3) {
            cur->ep = c[pos + 2] & 0x0f;
            cur->mps = (int)rd16(c + pos + 4) & 0x7ff;
            cur->interval = c[pos + 6];
            if (cur->ep && cur->mps >= 3) d->nhid++;
            cur = 0;
        }
        pos += len;
    }
    return total >= 6 ? c[5] : 1;
}

/* A mass-storage interface speaking SCSI over Bulk-Only (class 8,
 * subclass 6, protocol 0x50) and its two bulk endpoints, into d */
static void parse_msc(struct usb_device *d, unsigned char *c, int total)
{
    int pos = 0, in_msc = 0;
    d->msc_iface = -1;
    d->bulk_in = d->bulk_out = 0;
    while (pos + 2 <= total) {
        int len = c[pos], type = c[pos + 1];
        if (len < 2 || pos + len > total) break;
        if (type == 4 && len >= 9) {
            in_msc = d->msc_iface < 0 && c[pos + 5] == 8 && c[pos + 6] == 6 && c[pos + 7] == 0x50;
            if (in_msc) d->msc_iface = c[pos + 2];
        } else if (type == 5 && len >= 7 && in_msc && (c[pos + 3] & 3) == 2) {
            int num = c[pos + 2] & 0x0f, mps = (int)rd16(c + pos + 4) & 0x7ff;
            if (c[pos + 2] & 0x80) { d->bulk_in = num * 2 + 1; d->in_mps = mps; }
            else { d->bulk_out = num * 2; d->out_mps = mps; }
        }
        pos += len;
    }
    if (!d->bulk_in || !d->bulk_out) d->msc_iface = -1;
}

static void read_product(struct usb_device *d, int index)
{
    if (!index) return;
    kmemset((char *)sdesc, 0, sizeof sdesc);
    int lang = 0x409;
    if (xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x300, 0, sdesc, 4) >= 4 &&
        sdesc[0] >= 4 && sdesc[1] == 3) lang = (int)rd16(sdesc + 2);
    kmemset((char *)sdesc, 0, sizeof sdesc);
    int n = xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x300 | index, lang, sdesc, 255);
    if (n < 2 || sdesc[1] != 3 || sdesc[0] < 2) return;
    int chars = (sdesc[0] - 2) / 2;
    if (chars > (int)sizeof d->product - 1) chars = (int)sizeof d->product - 1;
    for (int i = 0; i < chars; i++) {
        int c = sdesc[2 + i * 2] | (sdesc[3 + i * 2] << 8);
        d->product[i] = c >= 32 && c < 127 ? (char)c : '?';
    }
    d->product[chars] = 0;
}

/* Read the device and configuration descriptors. The first eight bytes
 * give EP0's real maximum packet size, which the slot context gets by
 * Evaluate Context before the whole device descriptor is read again. */
static int read_descriptors(struct usb_device *d)
{
    kmemset((char *)desc, 0, USB_BUF);
    if (xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x100, 0, desc, 8) < 8) return -1;
    /* bMaxPacketSize0 is the size, except on USB 3 where it is the
     * exponent (9: 512 bytes, the only one allowed) */
    int mps = d->speed >= USB_SPEED_SUPER ? (desc[7] == 9 ? 512 : -1) : desc[7];
    int initial = usb_ep0_initial(d->speed);
    if (mps != 8 && mps != 16 && mps != 32 && mps != 64 && mps != 512) return -1;
    if (mps != initial && xhci_ep0_maxpacket(d, mps) < 0) return -1;
    if (xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x100, 0, desc, 18) < 18) return -1;
    d->vid = (int)rd16(desc + 8);
    d->pid = (int)rd16(desc + 10);
    d->devclass = desc[4];
    d->subclass = desc[5];
    d->protocol = desc[6];
    int product = desc[15];
    kprintf("usb: device %s %04x:%04x\n", d->path, d->vid, d->pid);

    if (xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x200, 0, desc, 9) < 9) return -1;
    int total = (int)rd16(desc + 2);
    if (total < 9 || total > USB_BUF) return -1;
    if (xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x200, 0, desc, total) < total) return -1;
    d->configuration = parse_config(d, desc, total);
    parse_msc(d, desc, total);
    read_product(d, product);
    return 0;
}

static int hub_port_status(struct usb_device *hub, int port, unsigned int *status, unsigned int *change)
{
    unsigned char st[4];
    if (xhci_control(hub, 0xa3, USB_REQ_GET_STATUS, 0, port, st, 4) < 4) return -1;
    *status = rd16(st);
    *change = rd16(st + 2);
    return 0;
}

static int hub_feature(struct usb_device *hub, int req, int feature, int port)
{
    return xhci_control(hub, 0x23, req, feature, port, 0, 0);
}

/* Reset one downstream hub port and decode the speed of the device on
 * it. QEMU completes the reset inside the request; real hubs report it
 * later through C_PORT_RESET, and both shapes pass the same poll. */
static int hub_reset_port(struct usb_device *hub, int port, int *speed)
{
    unsigned int st, ch;
    hub_feature(hub, USB_REQ_CLEAR_FEATURE, HUB_FEATURE_C_CONNECTION, port);
    if (hub_feature(hub, USB_REQ_SET_FEATURE, HUB_FEATURE_RESET, port) < 0) return -1;
    long end = arch_clock_ms() + 500;
    for (;;) {
        if (hub_port_status(hub, port, &st, &ch) < 0) { kprintf("usb: hub %s port %d status failed after reset\n", hub->path, port); return -1; }
        if (!(st & HUB_PORT_RESET) && (ch & HUB_CHANGE_RESET)) break;
        if (arch_clock_ms() >= end) { kprintf("usb: hub %s port %d reset timeout, status %x change %x\n", hub->path, port, st, ch); return -1; }
        wait_ms(10);
    }
    hub_feature(hub, USB_REQ_CLEAR_FEATURE, HUB_FEATURE_C_RESET, port);
    if (hub_port_status(hub, port, &st, &ch) < 0) return -1;
    if (!(st & HUB_PORT_CONNECTION) || !(st & HUB_PORT_ENABLE)) { kprintf("usb: hub %s port %d not enabled, status %x change %x\n", hub->path, port, st, ch); return -1; }
    *speed = st & HUB_PORT_LOW_SPEED ? USB_SPEED_LOW :
             st & HUB_PORT_HIGH_SPEED ? USB_SPEED_HIGH : USB_SPEED_FULL;
    wait_ms(10);                    /* USB 7.1.7.3 reset recovery */
    return 0;
}

static void decimal(char *out, int v)
{
    char rev[12];
    int n = 0, t = 0;
    do { rev[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) out[t++] = rev[--n];
    out[t] = 0;
}

static void path_child(char *out, struct usb_device *parent, int port)
{
    char num[12];
    decimal(num, port);
    int i = 0;
    if (!parent) { safestrcpy(out, num, 24); return; }
    while (parent->path[i] && i < 20) { out[i] = parent->path[i]; i++; }
    out[i++] = '.';
    for (int k = 0; num[k] && i < 23; k++) out[i++] = num[k];
    out[i] = 0;
}

static struct usb_device *device_new(void)
{
    for (int i = 0; i < USB_MAX_DEV; i++)
        if (!usb_devices[i].used) {
            kmemset((char *)&usb_devices[i], 0, sizeof usb_devices[i]);
            usb_devices[i].used = 1;
            usb_devices[i].devnum = ++usb_count;
            return &usb_devices[i];
        }
    return 0;
}

static int enumerate_device(struct usb_device *parent, int parent_port, int root_port,
                            int speed, unsigned int route, int depth, char *path);
static int attach_hub_port(struct usb_device *hub, int p);

/* Configure the hub in USB and in xHCI, power its ports and enumerate
 * the devices connected to them. The interrupt status endpoint is left
 * out: this first hub driver is polled. */
static int scan_hub(struct usb_device *hub)
{
    if (hub->configuration > 0 &&
        xhci_control(hub, 0, USB_REQ_SET_CONFIGURATION, hub->configuration, 0, 0, 0) < 0)
        return -1;

    kmemset((char *)desc, 0, USB_BUF);
    if (xhci_control(hub, 0xa0, USB_REQ_GET_DESCRIPTOR, HUB_DT_HUB << 8, 0, desc, 9) < 8 ||
        desc[1] != HUB_DT_HUB) return -1;
    hub->hub = 1;
    hub->hub_ports = desc[2];
    unsigned int characteristics = rd16(desc + 3);
    hub->hub_ttt = hub->speed == USB_SPEED_HIGH ? (int)((characteristics >> 5) & 3) : 0;
    hub->hub_power_ms = desc[5] * 2;

    /* A multi-TT hub starts on its single-TT interface. Try the multi-TT
     * alternate setting; MTT in the slot context says whether it took. */
    hub->mtt = 0;
    if (hub->speed == USB_SPEED_HIGH && hub->protocol == 2 &&
        xhci_control(hub, 1, USB_REQ_SET_INTERFACE, 1, 0, 0, 0) >= 0)
        hub->mtt = 1;
    if (xhci_update_hub(hub) < 0) {
        kprintf("usb: hub %s slot update failed\n", hub->path);
        return -1;
    }
    kprintf("usb: hub %s, %d ports, speed %d\n", hub->path, hub->hub_ports, hub->speed);

    for (int p = 1; p <= hub->hub_ports; p++)
        hub_feature(hub, USB_REQ_SET_FEATURE, HUB_FEATURE_POWER, p);
    wait_ms(hub->hub_power_ms > 20 ? hub->hub_power_ms : 20);
    if (hub->depth >= USB_HUB_DEPTH) {
        kprintf("usb: hub %s is at the nesting limit\n", hub->path);
        return 0;
    }

    for (int p = 1; p <= hub->hub_ports; p++) {
        unsigned int st, ch;
        if (hub_port_status(hub, p, &st, &ch) < 0) continue;
        if (ch & HUB_PORT_CONNECTION) hub_feature(hub, USB_REQ_CLEAR_FEATURE, HUB_FEATURE_C_CONNECTION, p);
        if (st & HUB_PORT_CONNECTION) attach_hub_port(hub, p);
    }
    return 0;
}

/* the device on a hub's port p: reset, then enumerated */
static int attach_hub_port(struct usb_device *hub, int p)
{
    int speed;
    if (hub_reset_port(hub, p, &speed) < 0) {
        kprintf("usb: hub %s port %d reset failed\n", hub->path, p);
        return -1;
    }
    unsigned int nibble = p > 15 ? 15U : (unsigned int)p;
    unsigned int route = hub->route | (nibble << (hub->depth * 4));
    char path[24];
    path_child(path, hub, p);
    return enumerate_device(hub, p, hub->root_port, speed, route, hub->depth + 1, path);
}

/* Address one device, read its descriptors and remember it. Hubs are
 * walked recursively; keyboards are configured after the whole tree is
 * done, so their interrupt events cannot interleave with boot
 * enumeration. */
static int enumerate_device(struct usb_device *parent, int parent_port, int root_port,
                            int speed, unsigned int route, int depth, char *path)
{
    struct usb_device *d = device_new();
    if (!d) return -1;
    d->speed = speed;
    d->root_port = root_port;
    d->route = route;
    d->depth = depth;
    safestrcpy(d->path, path, sizeof d->path);
    if (parent && (speed == USB_SPEED_LOW || speed == USB_SPEED_FULL)) {
        if (parent->speed == USB_SPEED_HIGH) {
            d->tt_slot = parent->slot;
            d->tt_port = parent_port;
            d->tt_mtt = parent->mtt;
        } else {
            d->tt_slot = parent->tt_slot;
            d->tt_port = parent->tt_port;
            d->tt_mtt = parent->tt_mtt;
        }
    }

    if (xhci_device_open(d) < 0 || xhci_address_device(d) < 0) {
        kprintf("usb: device %s slot/address failed\n", path);
        return -1;
    }
    if (read_descriptors(d) < 0) {
        kprintf("usb: device %s descriptor read failed\n", path);
        return -1;
    }
    if (d->devclass == 9) {
        d->driver = USB_DRIVER_HUB;
        scan_hub(d);
    } else if (d->msc_iface >= 0) {
        usb_msc_attach(d);
        d->nhid = 0;
    }                       /* HID interfaces start after the walk: configure_hids */
    return 0;
}

static int ep_interval(struct usb_device *d, int ms)
{
    if (d->speed == USB_SPEED_HIGH) {      /* high speed: 2^(n-1) microframes */
        if (ms < 1) return 0;
        return ms - 1 > 15 ? 15 : ms - 1;
    }
    int power = 1, log2 = 0;               /* FS/LS interrupt: floor(log2(ms)) + 3 */
    while (power * 2 <= ms && log2 < 7) { power *= 2; log2++; }
    return log2 + 3;
}

/* An interface's report descriptor, parsed: 1 when it describes the
 * kind of report the interface is for (a mouse's X and Y, a keyboard's
 * modifiers and key array). Devices that ignore SET_PROTOCOL(boot), a
 * receiver's mouse among them, send their report protocol all the same:
 * a report ID first, 12-bit motion after 16 buttons. */
static unsigned char rdesc[1024];

static int read_report_descriptor(struct usb_device *d, struct usb_hid *h)
{
    int want = h->rdesc_len;
    if (want <= 0) return 0;
    if (want > (int)sizeof rdesc) want = (int)sizeof rdesc;
    int n = xhci_control(d, 0x81, USB_REQ_GET_DESCRIPTOR, 0x2200, h->iface, rdesc, want);
    if (n <= 0 || hid_parse(rdesc, n, &h->layout) < 0) return 0;
    return h->kind == HID_MOUSE ? h->layout.nmouse > 0 : h->layout.nkbd > 0;
}

/* a device's HID interfaces: their endpoints, the configuration; on
 * each the report protocol when its descriptor parsed, else the boot
 * protocol and its fixed layout; then their first transfers */
static int configure_hid(struct usb_device *d)
{
    for (int i = 0; i < d->nhid; i++)
        if (xhci_config_interrupt(d, &d->hid[i], ep_interval(d, d->hid[i].interval)) < 0) return -1;
    if (xhci_control(d, 0, USB_REQ_SET_CONFIGURATION, d->configuration, 0, 0, 0) < 0)
        return -1;
    for (int i = 0; i < d->nhid; i++) {
        struct usb_hid *h = &d->hid[i];
        h->parsed = read_report_descriptor(d, h);
        if (h->parsed) xhci_control(d, 0x21, 0x0b, 1, h->iface, 0, 0);   /* SET_PROTOCOL: report (the default) */
        else if (xhci_control(d, 0x21, 0x0b, 0, h->iface, 0, 0) < 0)  /* SET_PROTOCOL: boot */
            return -1;
    }
    d->driver = USB_DRIVER_HID;
    for (int i = 0; i < d->nhid; i++) xhci_interrupt_start(d, &d->hid[i]);
    return 0;
}

/* every HID boot keyboard and mouse not yet started, each typing or
 * pointing on its own: the number of keyboards */
static int configure_hids(void)
{
    int n = 0;
    for (int i = 0; i < USB_MAX_DEV; i++) {
        struct usb_device *d = &usb_devices[i];
        if (!d->used || !d->nhid || d->driver != USB_DRIVER_NONE) continue;
        if (configure_hid(d) < 0) {
            kprintf("usb: %s: HID setup failed\n", d->path);
            continue;
        }
        for (int k = 0; k < d->nhid; k++) {
            struct usb_hid *h = &d->hid[k];
            char *how = !h->parsed ? "boot layout" : h->layout.ids ? "report IDs" : "report descriptor";
            if (h->kind == HID_KEYBOARD) {
                kprintf("usbkbd: HID boot keyboard, port %s, interface %d endpoint %d IN, %s\n",
                        d->path, h->iface, h->ep, how);
                n++;
            } else kprintf("usbmouse: HID boot mouse, port %s, interface %d endpoint %d IN, %s\n",
                           d->path, h->iface, h->ep, how);
        }
    }
    return n;
}

/* Caps Lock and Num Lock on every keyboard's LEDs (SET_REPORT, the
 * output report): usbd does it, as the lock state changes and for a
 * keyboard that came, since a control transfer sleeps */
static void sync_leds(void)
{
    int want = usb_kbd_leds();
    for (int i = 0; i < USB_MAX_DEV; i++) {
        struct usb_device *d = &usb_devices[i];
        if (!d->used || d->driver != USB_DRIVER_HID) continue;
        for (int k = 0; k < d->nhid; k++) {
            struct usb_hid *h = &d->hid[k];
            if (h->kind != HID_KEYBOARD || h->leds_sent == want) continue;
            unsigned char v = (unsigned char)want;
            h->leds_sent = want;              /* a keyboard without LEDs may refuse: not again */
            xhci_control(d, 0x21, 0x09, 0x200, h->iface, &v, 1);
        }
    }
}

/* Reset every connected root port and enumerate its device. */
/* the device on root port p: reset, then enumerated */
static int attach_root_port(int p)
{
    if (xhci_reset_port(p) < 0) {
        kprintf("xhci: port %d reset failed, portsc %x\n", p, xhci_port_status(p));
        return -1;
    }
    int speed = (int)((xhci_port_status(p) >> 10) & 0xf);
    if (!speed) return -1;
    kprintf("usb: port %d speed %d\n", p, speed);
    char path[24];
    decimal(path, p);
    return enumerate_device(0, 0, p, speed, 0, 0, path);
}

/* Reset every connected root port and enumerate its device. */
static int scan_root_ports(void)
{
    int found = 0;
    for (int p = 1; p <= xhci_port_count(); p++)
        if ((xhci_port_take_changes(p) & 1U) && attach_root_port(p) == 0) found++;
    return found;
}

/* ---- hotplug: polled from hart 0's tick, twice a second ---- */

static int usb_running;

/* path is prefix's or below it (prefix "1.2" covers "1.2" and "1.2.3") */
static int under(const char *path, const char *prefix)
{
    int i = 0;
    while (prefix[i] && path[i] == prefix[i]) i++;
    return !prefix[i] && (!path[i] || path[i] == '.');
}

/* the device at path and everything behind it are gone */
static void detach_path(const char *path)
{
    for (int i = 0; i < USB_MAX_DEV; i++) {
        struct usb_device *d = &usb_devices[i];
        if (!d->used || !under(d->path, path)) continue;
        kprintf("usb: device %s %04x:%04x gone\n", d->path, d->vid, d->pid);
        if (d->driver == USB_DRIVER_MSC) usb_msc_detach(d);
        for (int k = 0; d->driver == USB_DRIVER_HID && k < d->nhid; k++)
            if (d->hid[k].kind == HID_KEYBOARD) usb_kbd_gone();   /* its held key stops repeating */
        d->nhid = 0;
        d->driver = USB_DRIVER_NONE;
        xhci_device_close(d);
        d->used = 0;
    }
}

static struct usb_device *device_at(const char *path)
{
    for (int i = 0; i < USB_MAX_DEV; i++)
        if (usb_devices[i].used && !kstrcmp(usb_devices[i].path, (char *)path)) return &usb_devices[i];
    return 0;
}

/* Connections that changed since the last look, on the root ports and
 * on every hub's ports: a device that came is enumerated and its driver
 * started, one that went is detached with what is behind it. */
static void scan_changes(void)
{
    int came = 0;
    char path[24];
    for (int p = 1; p <= xhci_port_count(); p++) {
        unsigned int v = xhci_port_take_changes(p);
        decimal(path, p);
        struct usb_device *d = device_at(path);
        if (!(v & 1U) && d) detach_path(path);
        else if ((v & 1U) && !d && attach_root_port(p) == 0) came++;
    }
    for (int i = 0; i < USB_MAX_DEV; i++) {
        struct usb_device *hub = &usb_devices[i];
        if (!hub->used || !hub->hub) continue;
        for (int p = 1; p <= hub->hub_ports; p++) {
            unsigned int st, ch;
            if (hub_port_status(hub, p, &st, &ch) < 0) continue;
            path_child(path, hub, p);
            struct usb_device *d = device_at(path);
            int slot = p < 16 ? p : 15;
            if (ch & HUB_PORT_CONNECTION) {         /* it changed: what was there is gone */
                hub_feature(hub, USB_REQ_CLEAR_FEATURE, HUB_FEATURE_C_CONNECTION, p);
                if (d) detach_path(path);
                d = 0;
                hub->hub_tries[slot] = 3;
                wait_ms(100);                       /* the plug's contacts settle (USB 2.0 7.1.7.3) */
                if (hub_port_status(hub, p, &st, &ch) < 0) continue;
            }
            /* connected and nothing there: a plug that bounced gets a few
             * more tries, not one */
            if (!(st & HUB_PORT_CONNECTION) || d || !hub->hub_tries[slot]) continue;
            if (attach_hub_port(hub, p) == 0) { came++; hub->hub_tries[slot] = 0; }
            else hub->hub_tries[slot]--;
        }
    }
    if (came) configure_hids();
}

/* usbd, the kernel thread behind hotplug: a root port's status change
 * event wakes it (and it looks at the hubs' ports every half second);
 * it enumerates with sleeping waits, never inside the tick. A change of
 * the lock keys wakes it too, for the keyboards' LEDs. */
static void usbd(void)
{
    for (;;) {
        usb_lock();
        scan_changes();
        sync_leds();
        usb_unlock();
        ksleep_until(xhci_port_chan(), arch_clock_ms() + 500);
    }
}

void rv_proc_usb(void)
{
    static char *drivers[] = { "none", "hub", "", "usbmsc" };
    for (int i = 0; i < USB_MAX_DEV; i++) {
        struct usb_device *d = &usb_devices[i];
        if (!d->used) continue;
        procfs_put("path="); procfs_put(d->path);
        procfs_put(" dev="); procfs_putn(d->devnum);
        procfs_put(" speed="); procfs_putn(d->speed);
        procfs_put(" id="); procfs_puthex(d->vid, 4); procfs_put(":"); procfs_puthex(d->pid, 4);
        procfs_put(" class="); procfs_puthex(d->devclass, 2);
        procfs_put(" driver="); procfs_put(drivers[d->driver]);
        for (int k = 0; d->driver == USB_DRIVER_HID && k < d->nhid; k++) {
            if (k) procfs_put(",");
            procfs_put(d->hid[k].kind == HID_KEYBOARD ? "usbkbd" : "usbmouse");
        }
        if (d->product[0]) { procfs_put(" product="); procfs_put(d->product); }
        procfs_put("\n");
    }
}

/* USB is on unless the boot arguments say usb=0 */
static int usb_arg(const char *args)
{
    for (const char *p = args; p && *p;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *word = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (p - word == 5 && word[0] == 'u' && word[1] == 's' && word[2] == 'b' &&
            word[3] == '=' && word[4] == '0') return 0;
    }
    return 1;
}

int rv_usb_start(const char *args)
{
    if (!usb_arg(args)) return 0;
    long rc = rv_pci_init();
    if (rc < 0) {
        kprintf("usb: no usable PCIe host or memory window\n");
        return 0;
    }
    long mmio = rv_pci_xhci();
    if (!mmio) {
        kprintf("usb: no xHCI controller found\n");
        return 0;
    }
    rc = xhci_controller(mmio);
    if (rc == 0) {
        int found = scan_root_ports();
        if (found && !configure_hids()) kprintf("usb: no keyboard among the devices\n");
        if (!found) kprintf("usb: no USB devices found; watching the ports\n");
        usb_running = 1;
        if (!kthread_start(usbd, "usbd")) kprintf("usb: no slot for usbd: no hotplug\n");
    }
    if (rc < 0) kprintf("usb: the xHCI controller did not start\n");
    return 0;
}

#endif
