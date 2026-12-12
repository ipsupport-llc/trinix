/* virtio-console MULTIPORT. Poll under the kernel lock on hart 0's
 * tick. Leave a full receive buffer with the reader for back pressure. */
#include "../../kernel.h"
#ifdef __x86_64__
#include "../../vport.h"
#include "virtio.h"

#define MULTIPORT 2
#define DEVICE_READY 0
#define PORT_ADD 1
#define PORT_REMOVE 2
#define PORT_READY 3
#define CONSOLE_PORT 4
#define PORT_OPEN 6
#define PORT_NAME 7
#define CONTROL_SIZE 512

struct control { unsigned int id; unsigned short event, value; };
struct port {
    struct vioq rx, tx;
    char *in, *out;
    char name[DIRSIZ];
    int added, opened, connected, busy;
    long at, len;
};

static struct vio dev;
static struct vioq input, output;
static struct control msg;
static char *controls;
static struct port ports[NVPORT];
static int count, nctl;

static void post(struct vioq *q, int id, char *buf, long len, int flags)
{
    q->desc[id].addr = V2P(buf);
    q->desc[id].len = len;
    q->desc[id].flags = flags;
    q->avail[2 + q->avail[1] % q->qsz] = id;
    q->avail[1]++;
    vio_notify(&dev, q);
}

static int control(int id, int event, int value)
{
    if (output.avail[1] != output.usedf[1]) return -EIO;
    msg.id = id;
    msg.event = event;
    msg.value = value;
    post(&output, 0, (char *)&msg, sizeof msg, 0);
    long start = clock_ms();
    while (output.avail[1] != output.usedf[1])
        if (clock_ms() - start > 100) return -EIO;
    return 0;
}

static void receive(struct port *p)
{
    p->at = p->len = 0;
    post(&p->rx, 0, p->in, PAGE, VD_WRITE);
}

static void event(struct control *m, long len)
{
    if (len < 8 || m->id >= count) return;
    int id = m->id;
    struct port *p = &ports[id];
    switch (m->event) {
    case PORT_ADD:
        p->added = 1;
        control(id, PORT_READY, 1);
        break;
    case PORT_NAME:
        len -= 8;
        char *s = (char *)m + 8;
        if (len && !s[len - 1]) len--;
        if (!len || len >= DIRSIZ || s[0] == '.') return;
        for (int i = 0; i < len; i++) if (!s[i] || s[i] == '/') return;
        kmemcpy(p->name, s, len);
        p->name[len] = 0;
        break;
    case CONSOLE_PORT:
        /* The system console stays on the UART. A named console
         * can still be used as a byte stream. */
        p->connected = 1;
        break;
    case PORT_OPEN:
        p->connected = m->value;
        break;
    case PORT_REMOVE:
        p->added = p->connected = 0;
        p->name[0] = 0;
        break;
    }
    wakeup((long)p);
}

static unsigned int *take(struct vioq *q)
{
    unsigned int *e = (unsigned int *)(q->usedf + 2) + 2 * (q->last_used % q->qsz);
    VQ_SEEN(*q);
    return e;
}

void vport_tick(void)
{
    if (!count) return;
    vio_ack(&dev);
    for (int i = 0; i < nctl && input.usedf[1] != input.last_used; i++) {
        unsigned int *e = take(&input);
        int id = e[0];
        if (id < 0 || id >= nctl) continue;
        char *buf = controls + id * CONTROL_SIZE;
        if (e[1] <= CONTROL_SIZE) event((struct control *)buf, e[1]);
        post(&input, id, buf, CONTROL_SIZE, VD_WRITE);
    }
    for (int i = 0; i < count; i++) {
        struct port *p = &ports[i];
        if (p->tx.usedf[1] != p->tx.last_used) {
            VQ_SEEN(p->tx);
            p->busy = 0;
            wakeup((long)p);
        }
        if (p->rx.usedf[1] != p->rx.last_used) {
            unsigned int *e = take(&p->rx);
            p->len = e[1];
            if (!p->opened || !p->len || p->len > PAGE) receive(p);
            else wakeup((long)p);
        }
    }
}

void vport_init(void)
{
    if (vio_find(&dev, 0x1003, 0x1043) || vio_begin(&dev, MULTIPORT) || !(dev.feat & MULTIPORT)) return;
    long n = vio_cfg_read(&dev, 4, 4);
    if (!n || n > NVPORT) return;
    if (vio_queue_setup(&dev, &input, 2) || vio_queue_setup(&dev, &output, 3)) return;
    nctl = input.qsz < 32 ? input.qsz : 32;
    controls = frames_alloc((nctl * CONTROL_SIZE + PAGE - 1) / PAGE);
    if (!controls) return;
    for (int i = 0; i < n; i++) {
        struct port *p = &ports[i];
        int q = i ? 2 * i + 2 : 0;
        if (vio_queue_setup(&dev, &p->rx, q) || vio_queue_setup(&dev, &p->tx, q + 1)) return;
        p->in = frames_alloc(2);
        if (!p->in) return;
        p->out = p->in + PAGE;
    }
    vio_ready(&dev);
    for (int i = 0; i < nctl; i++) post(&input, i, controls + i * CONTROL_SIZE, CONTROL_SIZE, VD_WRITE);
    for (int i = 0; i < n; i++) receive(&ports[i]);
    count = n;
    control(0, DEVICE_READY, 1);
}

char *vport_name(int id)
{
    struct port *p = &ports[id];
    return p->added && p->name[0] ? p->name : 0;
}

long vport_open(long id)
{
    if (id < 0 || id >= count || !vport_name(id)) return -ENXIO;
    if (ports[id].opened) return -EBUSY;
    if (control(id, PORT_OPEN, 1)) return -EIO;
    ports[id].opened = 1;
    return 0;
}

void vport_close(long id)
{
    struct port *p = &ports[id];
    p->opened = 0;
    if (p->added) control(id, PORT_OPEN, 0);
    if (p->len) receive(p);
}

long vport_chan(long id) { return (long)&ports[id]; }

long vport_poll(long id)
{
    struct port *p = &ports[id];
    if (!p->added) return POLLHUP;
    return (p->len ? POLLIN : 0) + (p->connected && !p->busy ? POLLOUT : 0);
}

long vport_io(struct file *f, long va, long n, int write)
{
    long id = f->ip->minor;
    struct port *p = &ports[id];
    if (!n) return 0;
    if (!p->added) return -EIO;
    if (!(vport_poll(id) & (write ? POLLOUT : POLLIN))) {
        if (f->nonblock) return -EAGAIN;
        sleep_on((long)p);
        return 0;
    }
    if (write) {
        if (n > PAGE) n = PAGE;
        if (copyin(cur, p->out, va, n) < 0) return -EFAULT;
        p->busy = 1;
        post(&p->tx, 0, p->out, n, 0);
    } else {
        if (n > p->len) n = p->len;
        if (copyout(cur, va, p->in + p->at, n) < 0) return -EFAULT;
        p->at += n;
        p->len -= n;
        if (!p->len) receive(p);
    }
    return n;
}
#endif
