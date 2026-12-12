/* usbmouse.c - HID mice. A mouse whose report descriptor parsed
 * (hidparse.c) is read by it: the report ID, buttons 1-3 (left, right,
 * middle), X, Y and the wheel at their bits and widths; an absolute
 * pointer moves by the difference to its last position. Otherwise the
 * boot layout: byte 0 the buttons, bytes 1 and 2 the motion (down
 * positive), byte 3, when the report has it, the wheel (positive away
 * from the user). An absolute pointer (QEMU's usb-tablet) reports where
 * it is, with its axes' logical maxima. Reports arrive in the xHCI
 * event dispatch; they wait in a small queue until usb_hid_flush hands
 * them to /dev/mouse (mouse.c), for moused. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "usb.h"

#define MQ 32

static struct { int buttons, absolute; long dx, dy, wheel, xmax, ymax; } mq[MQ];
static unsigned int mq_head, mq_tail;

/* absolute: dx, dy are the position, in 0..xmax, 0..ymax */
static void queue(int buttons, long dx, long dy, long wheel, int absolute, long xmax, long ymax)
{
    if (mq_tail - mq_head >= MQ) mq_head++;            /* full: the oldest motion goes */
    unsigned int i = mq_tail % MQ;
    mq[i].buttons = buttons & 7;
    mq[i].dx = dx;
    mq[i].dy = dy;
    mq[i].wheel = wheel;
    mq[i].absolute = absolute;
    mq[i].xmax = xmax;
    mq[i].ymax = ymax;
    mq_tail++;
}

void usb_mouse_report(struct usb_hid *h, int len)
{
    unsigned char *r = h->report;
    if (!h->parsed) {
        if (len >= 3) queue(r[0], (signed char)r[1], (signed char)r[2], len >= 4 ? (signed char)r[3] : 0, 0, 0, 0);
        return;
    }
    int skip = h->layout.ids ? 1 : 0;
    if (len <= skip) return;
    const struct hid_mouse_report *m = hid_mouse_of(&h->layout, skip ? r[0] : 0);
    if (!m) return;                       /* another report of the device: consumer keys, vendor */
    const unsigned char *data = r + skip;
    int n = len - skip;
    long x = hid_get(data, n, &m->x), y = hid_get(data, n, &m->y);
    int absolute = !m->x.relative && m->x.max > 0 && m->y.max > 0;
    queue((int)hid_get(data, n, &m->buttons), x, y, hid_get(data, n, &m->wheel), absolute, m->x.max, m->y.max);
}

void usb_mouse_flush(void)
{
    while (mq_head != mq_tail) {
        unsigned int i = mq_head++ % MQ;
        if (mq[i].absolute)
            mouse_input(mq[i].buttons, 0, 0, mq[i].wheel, 1, mq[i].dx, mq[i].dy, mq[i].xmax, mq[i].ymax);
        else
            mouse_input(mq[i].buttons, mq[i].dx, mq[i].dy, mq[i].wheel, 0, 0, 0, 0, 0);
    }
}

#endif
