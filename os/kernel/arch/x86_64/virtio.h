/* virtio.h - virtio over PCI for x86-64 (virtio.c): the modern
 * 1.x interface through the PCI capabilities (common, notify, ISR
 * and device configuration in memory BARs, VIRTIO_F_VERSION_1,
 * split virtqueues addressed in the common configuration) with
 * the legacy I/O-bar interface as the fallback for transitional
 * devices. Proxmox's defaults are modern-only devices on q35
 * or i440fx; QEMU's disable-modern gives the legacy ones
 * (docs/PORT-X86-64.md). The kernel's disk (disk.c) and the
 * tnic module share this; the boot loader has its own copy of
 * the same logic (os/boot/x86_64/loader.c). */
#ifndef X86_VIRTIO_H
#define X86_VIRTIO_H

struct vdesc { long addr; unsigned int len; unsigned short flags, next; };
#define VD_NEXT 1
#define VD_WRITE 2                      /* the device writes the buffer */

struct vioq {
    struct vdesc *desc;
    unsigned short *avail;              /* flags, idx, ring */
    unsigned short *usedf;              /* flags, idx, then {id, len} pairs */
    long qsz;
    long last_used;                     /* the used index seen, kept mod 2^16 as the device's is: VQ_SEEN */
    long notify_off;                    /* modern: the queue's notify offset */
    int idx;                            /* the queue's index on the device */
};

/* one used entry taken. The device's used index is 16 bits and wraps
 * after 65535; a count that kept growing never equalled it again, so
 * after 65536 requests the disk stopped waiting for its device (the
 * first "disk error" came a few requests later, in a self-build on
 * Proxmox) and the network card's receive loop would spin on stale
 * entries. qsz is a power of two, so % qsz is unchanged by the wrap. */
#define VQ_SEEN(q) ((q).last_used = ((q).last_used + 1) % 65536)

struct vio {
    int modern;                         /* 1: the 1.x capabilities, 0: legacy */
    long slot;                          /* the PCI address: bus * 32 + device */
    long line;                          /* firmware interrupt line, read at discovery */
    long io;                            /* legacy: the I/O BAR's base */
    long cfg_off;                       /* legacy: device config's offset in it */
    char *common, *notify, *isr, *cfg;  /* modern: the capabilities mapped */
    long mult;                          /* modern: the notify offset multiplier */
    long feat;                          /* the low feature word negotiated */
};

/* find a virtio PCI device (the legacy and modern-only device ids
 * of one kind), enable it and map its interface; 0 = found */
int vio_find(struct vio *v, long legacy_id, long modern_id);
/* reset, acknowledge, negotiate want (low feature bits; the
 * modern side adds VIRTIO_F_VERSION_1 and requires it offered);
 * 0 = the features are settled, queues may be set up */
long vio_offered(struct vio *v);
int vio_begin(struct vio *v, long want);
int vio_queue_setup(struct vio *v, struct vioq *q, int idx);
void vio_ready(struct vio *v);          /* DRIVER_OK: the queues live */
void vio_reset(struct vio *v);
void vio_notify(struct vio *v, struct vioq *q);
void vio_ack(struct vio *v);            /* take the device's interrupt */
/* the device configuration: 1, 2, 4 or 8 bytes at off */
long vio_cfg_read(struct vio *v, long off, int size);
void vio_cfg_write32(struct vio *v, long off, long value);
long vio_irq_line(struct vio *v);       /* the PIC line, for x_irq_route */
void vio_ack_line(long line);           /* every device's interrupt on that line */

#endif
