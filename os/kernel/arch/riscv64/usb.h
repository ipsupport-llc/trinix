/* USB enumeration shared by the xHCI driver and the device/hub logic. */
#ifndef RV_USB_H
#define RV_USB_H
#include "hidparse.h"

#define XHCI_RING 32                    /* 31 work TRBs plus the Link TRB */
#define XHCI_MAX_SLOT 32
#define USB_MAX_DEV 32
#define USB_BUF 512

#define USB_SPEED_FULL 1
#define USB_SPEED_LOW  2
#define USB_SPEED_HIGH 3
#define USB_SPEED_SUPER 4               /* USB 3: EP0 moves 512-byte packets */

#define USB_DRIVER_NONE 0
#define USB_DRIVER_HUB  1
#define USB_DRIVER_HID  2               /* boot keyboards and mice (usbkbd.c, usbmouse.c) */
#define USB_DRIVER_MSC  3

#define USB_HID_MAX 2                   /* a receiver has a keyboard and a mouse interface */
#define HID_KEYBOARD 1                  /* the boot protocol's interface protocols */
#define HID_MOUSE 2

struct xhci_trb {
    volatile unsigned int p0, p1, status, control;
};

struct xhci_ring {
    struct xhci_trb *trb;
    unsigned long phys;
    int enq, pcs;
};

/* one HID boot interface of a device and its interrupt IN endpoint:
 * its ring and report buffer live in the device's page (xhci.c) */
struct usb_hid {
    int kind, iface, ep, mps, interval, dci, len, err, active;
    struct xhci_ring ring;
    unsigned char *report;              /* 64 bytes */
    unsigned char prev[8];              /* a keyboard's last report, in the boot layout */
    int leds_sent;                      /* the lock LEDs it shows, -1 none sent yet */
    /* its report descriptor (usb.c): when it parsed, the device stays in
     * the report protocol and reports are read by it; else boot layout */
    int rdesc_len, parsed;
    struct hid_layout layout;
    long absx, absy;                    /* an absolute pointer's last position */
    int abs_seen;
};

struct usb_device {
    int used, slot, speed, root_port, depth;
    unsigned int route;
    int tt_slot, tt_port, tt_mtt, mtt;
    int hub, hub_ports, hub_ttt, hub_power_ms;
    unsigned char hub_tries[16];        /* hotplug: attach attempts left per port after a failure */
    int devnum, vid, pid, devclass, subclass, protocol, configuration;
    int driver;
    char path[24], product[48];
    unsigned char *mem;
    struct xhci_ring ctl;
    /* its HID boot interfaces: keyboards and mice, each typing or
     * pointing on its own (several devices, several interfaces) */
    struct usb_hid hid[USB_HID_MAX];
    int nhid;
    /* bulk endpoints: DCIs, max packets, rings, a page for the data */
    int bulk_in, bulk_out, in_mps, out_mps;
    unsigned char *bulkmem, *bulkbuf;
    struct xhci_ring bin, bout;
    /* each endpoint's last completion (xhci.c event dispatch): the
     * event's status word, and a flag the waiter sleeps on */
    unsigned int ep_status[32];
    unsigned char ep_done[32];
    /* mass storage (usbmsc.c): its interface, the last tag, the disk */
    int msc_iface;
    unsigned int msc_tag;
    struct blkdev disk;
};

extern struct usb_device usb_devices[USB_MAX_DEV];

int xhci_controller(long mmio);
int xhci_port_count(void);
unsigned int xhci_port_status(int port);
unsigned int xhci_port_take_changes(int port);
void xhci_device_close(struct usb_device *d);
int xhci_reset_port(int port);
int xhci_device_open(struct usb_device *d);
int xhci_address_device(struct usb_device *d);
int xhci_ep0_maxpacket(struct usb_device *d, int max_packet);
int xhci_update_hub(struct usb_device *d);
int xhci_config_interrupt(struct usb_device *d, struct usb_hid *h, int interval);
void xhci_interrupt_start(struct usb_device *d, struct usb_hid *h);
int xhci_config_bulk(struct usb_device *d, int in_dci, int in_mps, int out_dci, int out_mps);
int xhci_reset_bulk(struct usb_device *d, int dci);
int xhci_bulk(struct usb_device *d, int dci, unsigned char *data, int len, long ms);
void usb_lock(void);                          /* usb.c: one thread drives the stack at a time */
void usb_unlock(void);
long xhci_port_chan(void);                     /* what a root port's change event wakes */
int usb_msc_attach(struct usb_device *d);     /* usbmsc.c */
void usb_msc_detach(struct usb_device *d);
int usb_ep0_initial(int speed);               /* EP0's max packet before the descriptor says */
/* usbkbd.c and usbmouse.c: reports in, from the event dispatch */
void usb_kbd_report(struct usb_hid *h, int len);
void usb_kbd_gone(void);
int usb_kbd_leds(void);
int usb_hid_flush(void);                      /* deliver what came: 1 if the console has input */
void usb_kbd_tick(long now);
void usb_mouse_report(struct usb_hid *h, int len);
void usb_mouse_flush(void);
int xhci_control(struct usb_device *d, int bmreq, int req, int value, int index,
                 unsigned char *data, int len);

#endif
