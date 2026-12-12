/* mouse.c - /dev/mouse (mouse(4)): the mice's records for one reader,
 * moused(8), which holds the policy (the pointer, selection, paste, the
 * wheel, reports to programs) and acts on the screen through the
 * ioctls of sys/mouse.h (vt.c carries them out).
 *
 * The drivers (usbmouse.c on boards, ps2kbd.c's second port on x86-64)
 * call mouse_input from process context under the big kernel lock.
 * Nothing is kept while nobody has the device open: a mouse moved
 * before moused starts is not replayed later. Records stay apart while
 * there is room (moused clamps the pointer at the screen's edges after
 * each, as a mouse moved there would be); a full queue merges motion
 * into the last record while the buttons stay the same, and only then
 * drops the oldest. Each record carries the buttons held, not their
 * changes, so no drop leaves a button stuck. */
#include "kernel.h"
#include "vt.h"
#include <sys/mouse.h>

#define MQ 64

static struct mouse_event q[MQ];
static unsigned long qhead, qtail;
static int opened;

#define MOUSE_CHAN ((long)q)

void mouse_input(int buttons, long dx, long dy, long wheel, int absolute, long x, long y, long xmax, long ymax)
{
    if (!opened) return;
    long flags = absolute ? MOUSE_ABS : 0;
    if (qtail - qhead >= MQ) {
        struct mouse_event *last = &q[(qtail - 1) % MQ];
        if (last->buttons == buttons && last->flags == flags && !last->wheel && !wheel) {
            last->dx += dx;
            last->dy += dy;
            last->x = x;
            last->y = y;
            wakeup(MOUSE_CHAN);
            return;
        }
    }
    if (qtail - qhead >= MQ) qhead++;          /* full: the oldest goes */
    struct mouse_event *e = &q[qtail % MQ];
    e->buttons = buttons;
    e->dx = dx;
    e->dy = dy;
    e->wheel = wheel;
    e->flags = flags;
    e->x = x;
    e->y = y;
    e->xmax = xmax;
    e->ymax = ymax;
    qtail++;
    wakeup(MOUSE_CHAN);
}

/* one reader at a time: two daemons would fight over the pointer */
long mouse_open(struct file *f)
{
    (void)f;
    if (cur->uid != 0) return -EACCES;
    if (opened) return -EBUSY;
    opened = 1;
    qhead = qtail;
    return 0;
}

/* the reader is gone: so are the pointer and the highlight it set */
void mouse_close(struct file *f)
{
    (void)f;
    opened = 0;
    qhead = qtail;
    vt_mouse_release();
}

long mouse_read(struct file *f, long va, long n)
{
    long size = (long)sizeof(struct mouse_event), done = 0;
    if (n < size) return -EINVAL;
    if (qhead == qtail) {
        if (f->nonblock) return -EAGAIN;
        sleep_on(MOUSE_CHAN);
        return 0;
    }
    while (qhead != qtail && n - done >= size) {
        if (copyout(cur, va + done, (char *)&q[qhead % MQ], size) < 0) return done ? done : -EFAULT;
        qhead++;
        done += size;
    }
    return done;
}

long mouse_poll(struct file *f)
{
    (void)f;
    return qhead != qtail ? POLLIN : 0;
}

int mouse_chans(struct file *f, long *c)
{
    (void)f;
    c[0] = MOUSE_CHAN;
    return 1;
}

/* the screen's side (vt.c): root outside a jail only, whatever the node's
 * mode says (devfs modes can be changed): MOUSE_INPUT types for it */
long mouse_ioctl(struct file *f, long req, long va)
{
    (void)f;
    if (cur->uid != 0 || jailed()) return -EPERM;
    return vt_mouse_ioctl(req, va);
}
