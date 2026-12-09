/* usbmouse.c - HID mice. A mouse whose report descriptor parsed
 * (hidparse.c) is read by it: the report ID, buttons 1-3 (left, right,
 * middle), X, Y and the wheel at their bits and widths; an absolute
 * pointer moves by the difference to its last position. Otherwise the
 * boot layout: byte 0 the buttons, bytes 1 and 2 the motion (down
 * positive), byte 3, when the report has it, the wheel (positive away
 * from the user). Reports arrive in the xHCI event dispatch; they wait
 * in a small queue until usb_hid_flush hands them to the screen's
 * terminal (vt_mouse). Without a screen nobody takes them. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "usb.h"

#define MQ 32

static struct { int dx, dy, wheel, buttons; } mq[MQ];
static unsigned int mq_head, mq_tail;

static void queue(int buttons, long dx, long dy, long wheel)
{
    if (mq_tail - mq_head >= MQ) mq_head++;            /* full: the oldest motion goes */
    mq[mq_tail % MQ].buttons = buttons & 7;
    mq[mq_tail % MQ].dx = (int)dx;
    mq[mq_tail % MQ].dy = (int)dy;
    mq[mq_tail % MQ].wheel = (int)wheel;
    mq_tail++;
}

static long moved(long v, long *last, int relative, int seen)
{
    if (relative) return v;
    long d = seen ? v - *last : 0;
    *last = v;
    return d;
}

void usb_mouse_report(struct usb_hid *h, int len)
{
    unsigned char *r = h->report;
    if (!h->parsed) {
        if (len >= 3) queue(r[0], (signed char)r[1], (signed char)r[2], len >= 4 ? (signed char)r[3] : 0);
        return;
    }
    int skip = h->layout.ids ? 1 : 0;
    if (len <= skip) return;
    const struct hid_mouse_report *m = hid_mouse_of(&h->layout, skip ? r[0] : 0);
    if (!m) return;                       /* another report of the device: consumer keys, vendor */
    const unsigned char *data = r + skip;
    int n = len - skip;
    long x = hid_get(data, n, &m->x), y = hid_get(data, n, &m->y);
    long dx = moved(x, &h->absx, m->x.relative, h->abs_seen);
    long dy = moved(y, &h->absy, m->y.relative, h->abs_seen);
    h->abs_seen = 1;
    queue((int)hid_get(data, n, &m->buttons), dx, dy, hid_get(data, n, &m->wheel));
}

void usb_mouse_flush(void)
{
    if (!vt_screen()) { mq_head = mq_tail; return; }
    while (mq_head != mq_tail) {
        unsigned int i = mq_head++ % MQ;
        vt_mouse(mq[i].dx, mq[i].dy, mq[i].buttons, mq[i].wheel);
    }
}

#endif
