/* USB mass storage: the Bulk-Only Transport (a 31-byte command block
 * wrapper out, the data, a 13-byte status wrapper in) carrying SCSI
 * (INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY(10), READ(10),
 * WRITE(10)). Each stick becomes a raw disk of 512-byte sectors under
 * the next free name, sda, sdb, ... (blkdev.c, /dev/sdX); its state is
 * its usb_device's. Transfers are polled, with the kernel lock held, as
 * the SD's polled path is. Written from the USB Mass Storage Class
 * Bulk-Only Transport 1.0 and SCSI Block Commands specifications. */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "usb.h"

#define CBW_SIG 0x43425355U             /* "USBC" */
#define CSW_SIG 0x53425355U             /* "USBS" */
#define MSC_SECTOR 512
#define MSC_CHUNK 8                     /* sectors a command moves: a page */

static unsigned char cbw[31], csw[13];  /* under usb_lock */

static void put32(unsigned char *p, unsigned int v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i)); }
static unsigned int get32le(const unsigned char *p)
{
    return (unsigned int)p[0] | (unsigned int)p[1] << 8 | (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}
static unsigned int get32be(const unsigned char *p)
{
    return (unsigned int)p[0] << 24 | (unsigned int)p[1] << 16 | (unsigned int)p[2] << 8 | (unsigned int)p[3];
}

/* CLEAR_FEATURE(ENDPOINT_HALT) on the device's side of endpoint dci */
static void clear_halt(struct usb_device *d, int dci)
{
    int address = (dci / 2) | (dci & 1 ? 0x80 : 0);
    xhci_control(d, 0x02, 1, 0, address, 0, 0);
}

/* Reset recovery (BOT 5.3.4): the class reset, then both halts cleared */
static void reset_recovery(struct usb_device *d)
{
    xhci_control(d, 0x21, 0xff, 0, d->msc_iface, 0, 0);
    xhci_reset_bulk(d, d->bulk_in);
    clear_halt(d, d->bulk_in);
    xhci_reset_bulk(d, d->bulk_out);
    clear_halt(d, d->bulk_out);
}

/* the status wrapper; a stall on it is cleared and it is read once more */
static int read_csw(struct usb_device *d, unsigned int want)
{
    int n = xhci_bulk(d, d->bulk_in, csw, 13, 5000);
    if (n == -2) {
        clear_halt(d, d->bulk_in);
        n = xhci_bulk(d, d->bulk_in, csw, 13, 5000);
    }
    if (n != 13 || get32le(csw) != CSW_SIG || get32le(csw + 4) != want || csw[12] > 1) return -1;
    return csw[12];                     /* 0 passed, 1 failed (REQUEST SENSE says why) */
}

/* One SCSI command over BOT with len bytes of data (at most a page) in
 * or out: 0 passed, 1 the command failed, -1 the transport failed (the
 * device then got the reset recovery) */
static int bot(struct usb_device *d, const unsigned char *cdb, int cdblen, unsigned char *data, int len, int in)
{
    kmemset((char *)cbw, 0, sizeof cbw);
    put32(cbw, CBW_SIG);
    put32(cbw + 4, ++d->msc_tag);
    put32(cbw + 8, (unsigned int)len);
    cbw[12] = in ? 0x80 : 0;
    cbw[14] = (unsigned char)cdblen;
    for (int i = 0; i < cdblen; i++) cbw[15 + i] = cdb[i];
    if (xhci_bulk(d, d->bulk_out, cbw, 31, 5000) != 31) { reset_recovery(d); return -1; }
    if (len) {
        int n = xhci_bulk(d, in ? d->bulk_in : d->bulk_out, data, len, 10000);
        if (n == -2) clear_halt(d, in ? d->bulk_in : d->bulk_out);   /* the CSW still comes */
        else if (n < 0) { reset_recovery(d); return -1; }
    }
    int st = read_csw(d, d->msc_tag);
    if (st < 0) { reset_recovery(d); return -1; }
    return st;
}

static int scsi(struct usb_device *d, unsigned char op, unsigned char *data, int len, int in,
                unsigned long lba, int count)
{
    unsigned char cdb[10];
    kmemset((char *)cdb, 0, sizeof cdb);
    cdb[0] = op;
    int cdblen = 6;
    if (op == 0x12 || op == 0x03) cdb[4] = (unsigned char)len;          /* INQUIRY, REQUEST SENSE */
    if (op == 0x25 || op == 0x28 || op == 0x2a) {                       /* the 10-byte ones */
        cdblen = 10;
        cdb[2] = (unsigned char)(lba >> 24);
        cdb[3] = (unsigned char)(lba >> 16);
        cdb[4] = (unsigned char)(lba >> 8);
        cdb[5] = (unsigned char)lba;
        cdb[7] = (unsigned char)(count >> 8);
        cdb[8] = (unsigned char)count;
    }
    return bot(d, cdb, cdblen, data, len, in);
}

/* Until the medium answers TEST UNIT READY (a stick that just came up
 * says "becoming ready" a few times): 0, or -1 after some 5 s */
static int wait_ready(struct usb_device *d)
{
    unsigned char sense[18];
    long end = arch_clock_ms() + 5000;
    while (arch_clock_ms() < end) {
        int st = scsi(d, 0x00, 0, 0, 0, 0, 0);
        if (st == 0) return 0;
        if (st < 0) return -1;
        scsi(d, 0x03, sense, 18, 1, 0, 0);
    }
    return -1;
}

/* count (1..8) sectors of a stick from sector s: 0, or -1 */
static long disk_io(struct blkdev *b, long op, long s, long count, void *buf)
{
    struct usb_device *d = b->priv;
    if (s < 0 || count < 1 || count > MSC_CHUNK || s + count > b->sectors) return -1;
    int write = op == DISK_WRITE, rc = -1;
    usb_lock();
    if (d->used && d->disk.io)                    /* still there (usbd may have detached it) */
        for (int attempt = 0; attempt < 2 && rc; attempt++)
            if (scsi(d, write ? 0x2a : 0x28, buf, (int)count * MSC_SECTOR, !write, (unsigned long)s, (int)count) == 0)
                rc = 0;
    usb_unlock();
    return rc;
}

/* the vendor and product of an INQUIRY answer, spaces folded */
static void inquiry_name(const unsigned char *q, char *name, int size)
{
    int k = 0;
    for (int i = 8; i < 36 && k < size - 1; i++)
        if (q[i] >= 32 && q[i] < 127 && !(q[i] == ' ' && (k == 0 || name[k - 1] == ' '))) name[k++] = (char)q[i];
    while (k && name[k - 1] == ' ') k--;
    name[k] = 0;
}

/* a mass-storage interface with SCSI over BOT (usb.c found its bulk
 * endpoints): set it up and register its disk */
int usb_msc_attach(struct usb_device *d)
{
    unsigned char q[36];
    char name[26];
    if (xhci_control(d, 0, 9, d->configuration, 0, 0, 0) < 0 ||        /* SET_CONFIGURATION */
        xhci_config_bulk(d, d->bulk_in, d->in_mps, d->bulk_out, d->out_mps) < 0) {
        kprintf("usbmsc: %s: endpoints not configured\n", d->path);
        return -1;
    }
    d->driver = USB_DRIVER_MSC;
    if (scsi(d, 0x12, q, 36, 1, 0, 0) != 0) {                           /* INQUIRY */
        kprintf("usbmsc: %s: no answer to INQUIRY\n", d->path);
        return -1;
    }
    inquiry_name(q, name, sizeof name);
    if (q[0] & 0x1f) {                                                  /* not a direct-access block device */
        kprintf("usbmsc: %s: %s, peripheral type %d: not a disk\n", d->path, name, q[0] & 0x1f);
        return -1;
    }
    if (wait_ready(d) < 0 || scsi(d, 0x25, q, 8, 1, 0, 0) != 0) {      /* READ CAPACITY(10) */
        kprintf("usbmsc: %s: %s: no medium\n", d->path, name);
        return -1;
    }
    unsigned long last = get32be(q), size = get32be(q + 4);
    if (size != MSC_SECTOR) {
        kprintf("usbmsc: %s: %s: %ld-byte sectors are not handled\n", d->path, name, (long)size);
        return -1;
    }
    struct blkdev *b = &d->disk;
    b->sectors = (long)(last + 1);
    b->max = MSC_CHUNK;
    b->io = disk_io;
    b->partitions = 1;
    b->priv = d;
    if (blkdev_sd_name(b->name) < 0 || blkdev_register(b) < 0) {
        kprintf("usbmsc: %s: %s: no free disk name\n", d->path, name);
        return -1;
    }
    kprintf("usbmsc: %s: %s, %ld MB, /dev/%s\n", d->path, name, b->sectors / 2048, b->name);
    return 0;
}
/* the stick is gone: its disk with it (an open /dev/sdX then says ENXIO) */
void usb_msc_detach(struct usb_device *d)
{
    if (d->disk.io) {
        kprintf("usbmsc: %s: /dev/%s gone\n", d->path, d->disk.name);
        blkdev_unregister(&d->disk);
        d->disk.io = 0;
    }
}
#endif
