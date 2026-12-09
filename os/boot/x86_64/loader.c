/* loader.c - the x86-64 boot loader's second stage (os/boot/x86_64/
 * stage2.tas brings it to long mode at 0x20000, identity-mapped;
 * docs/PORT-X86-64.md §1). It is this machine's BIOS in the sense
 * of os/boot/boot.c: read the TFS boot block from the partition
 * the MBR named, pick the kernel slot by the same rules (a trial
 * slot gets its tries, a bad checksum or spent tries fall back to
 * the other slot, the boot block is written back), load the slot's
 * ELF64 kernel to its physical addresses, and hand over through
 * the kernel's Multiboot entry. There is no boot menu: a VM's
 * console may be nobody's terminal, and the slot is chosen with
 * kinstall instead; the boot arguments are empty.
 *
 * No libc and no allocator: fixed physical addresses only (the
 * virtio queue at 0x50000, the staged kernel file at 8 MiB, the
 * Multiboot information at 0x6000, the struct bootinfo at 0x7300
 * in the mailbox the MBR started at 0x7000; os/boot/x86_64/
 * mbr.tas has the layout). Messages go to COM1 and to the VGA
 * text screen alike. */
#include <sys/boot.h>

#define MAILBOX   0x7000L
#define BI_ADDR   0x7300L          /* the struct bootinfo for the kernel (mtrap.c) */
#define MB_ADDR   0x6000L          /* the Multiboot information */
#define MB_MMAP   0x6400L
#define MB_CMDLN  0x6800L
#define QUEUE     0x50000L         /* the virtio queue (page-aligned frames) */
#define STAGE     0x800000L        /* the slot's file, read here (up to 4 MiB) */
#define STAGE_END 0xC00000L
#define RAM_BASE  0x80000000L      /* the kernel's virtual offset (machine.h) */
#define BW        512              /* 8-byte words in a 4096-byte block */
#define COM1      0x3F8

long l_inb(long port);
void l_outb(long port, long v);
long l_inw(long port);
void l_outw(long port, long v);
long l_inl(long port);
void l_outl(long port, long v);
void l_handoff(long entry, long mbinfo);
void l_hang(void);
extern char _edata[], _end[];

static struct bootinfo *BI = (struct bootinfo *)BI_ADDR;
static long bb[BW];                /* the boot block */
static long part_lba;              /* the TFS partition's first sector */
static long memtop;                /* the end of usable RAM reaching 1 MiB */

/* ---- small things ---- */

void *memcpy(void *d, void *s, long n)
{
    char *dd = d, *ss = s;
    for (long i = 0; i < n; i++) dd[i] = ss[i];
    return d;
}

void *memset(void *d, int c, long n)
{
    char *dd = d;
    for (long i = 0; i < n; i++) dd[i] = (char)c;
    return d;
}

static long u32at(long addr)
{
    unsigned int v;
    memcpy((char *)&v, (char *)addr, 4);
    return v;
}

static void put32(long addr, long v) { memcpy((char *)addr, (char *)&v, 4); }

/* ---- the console ---- */

/* the VGA text screen too (0xB8000, 80x25): what Proxmox's
 * noVNC shows before any kernel runs; the slot messages go to
 * both. The cursor's place is this file's to keep, and the
 * CRTC's to show. */
static int vx, vy;

static void vputc(long c)
{
    volatile unsigned short *vga = (volatile unsigned short *)0xB8000L;
    if (c == '\r') { vx = 0; return; }
    if (c == '\n' || vx >= 80) {
        vx = 0;
        if (++vy >= 25) {
            for (long i = 0; i < 24 * 80; i++) vga[i] = vga[i + 80];
            for (long i = 24 * 80; i < 25 * 80; i++) vga[i] = 0x0720;
            vy = 24;
        }
        if (c == '\n') goto cur;
    }
    if (c >= 32 && c < 127) vga[vy * 80 + vx++] = (unsigned short)(0x0700 + c);
cur:
    l_outb(0x3D4, 14); l_outb(0x3D5, (vy * 80 + vx) / 256);
    l_outb(0x3D4, 15); l_outb(0x3D5, (vy * 80 + vx) % 256);
}

static void cputc(long c)
{
    for (long i = 0; i < 1000000; i++)
        if (l_inb(COM1 + 5) & 32) break;        /* THR empty */
    l_outb(COM1, c);
    vputc(c);
}

static void cputs(char *s) { for (; *s; s++) cputc(*s); }

static void cputn(long n)
{
    char b[24];
    int i = 24;
    if (n == 0) { cputc('0'); return; }
    if (n < 0) { cputc('-'); n = -n; }
    while (n) { b[--i] = (char)('0' + n % 10); n /= 10; }
    for (; i < 24; i++) cputc(b[i]);
}

static void fail(char *m)
{
    cputs("trinix loader: ");
    cputs(m);
    cputs("\r\n");
    l_hang();
}

/* ---- the disk: a virtio-blk PCI device, or target 0 LUN 0 on a
 * virtio-scsi controller, modern interface first, legacy as the
 * fallback - the kernel's drivers (virtio.c, disk.c) in the
 * loader's terms: identity addresses, the queue at QUEUE, one
 * 4096-byte block at a time ---- */
#define VD_NEXT 1
#define VD_WRITE 2

struct vdesc { long addr; unsigned int len; unsigned short flags, next; };

static struct vdesc *vio_desc = (struct vdesc *)QUEUE;
static void vdesc_set(int i, long addr, long len, long flags, long next)
{
    vio_desc[i].addr = addr;
    vio_desc[i].len = (unsigned int)len;
    vio_desc[i].flags = (unsigned short)flags;
    vio_desc[i].next = (unsigned short)next;
}

static long vio_qsz, vio_last_used, vio_blocks;
static int vio_modern, vio_scsi;        /* scsi: the request is a CDB, queue 2 */
static long vio_io, vio_cfg_off = 20, vio_mult, vio_noff;
static char *vio_common, *vio_notify, *vio_isr, *vio_cfg;
static unsigned short *vio_avail, *vio_usedf;
static long vio_hdr[2];
static unsigned char vio_statusb;
static char vio_buf[4096];         /* one block, device-visible (identity == physical) */

static long pci_read(long slot, long off)
{
    l_outl(0xCF8, (long)0x80000000L + (slot / 32) * 65536 + (slot % 32) * 2048 + (off & 252));
    return l_inl(0xCFC) & 0xFFFFFFFFL;
}

static void pci_write(long slot, long off, long v)
{
    l_outl(0xCF8, (long)0x80000000L + (slot / 32) * 65536 + (slot % 32) * 2048 + (off & 252));
    l_outl(0xCFC, v);
}

static long pci_r8(long slot, long off) { return pci_read(slot, off) >> ((off & 3) * 8) & 255; }

static long bar_base(long slot, long bar, int *io)
{
    long v = pci_read(slot, 16 + bar * 4);
    *io = (v & 1) != 0;
    if (*io) return v & 0xFFFFFFFCL;
    long base = v & 0xFFFFFFF0L;
    if ((v >> 1 & 3) == 2) base += pci_read(slot, 16 + (bar + 1) * 4) * 4294967296L;
    return base;
}

static long mrd8(char *p) { return *(volatile unsigned char *)p; }
static long mrd16(char *p) { return *(volatile unsigned short *)p; }
static long mrd32(char *p) { return *(volatile unsigned int *)p; }
static void mwr8(char *p, long v) { *(volatile unsigned char *)p = (unsigned char)v; }
static void mwr16(char *p, long v) { *(volatile unsigned short *)p = (unsigned short)v; }
static void mwr32(char *p, long v) { *(volatile unsigned int *)p = (unsigned int)v; }
static void mwr64(char *p, long v) { *(volatile long *)p = v; }

/* find one device kind and map its interface; 0 = found */
static int vio_find(long legacy_id, long modern_id)
{
    vio_modern = 0;
    vio_io = 0;
    vio_common = vio_notify = vio_isr = vio_cfg = 0;
    for (long bus = 0; bus < 256; bus++)
        for (long dev = 0; dev < 32; dev++) {
            long slot = bus * 32 + dev, id = pci_read(slot, 0);
            if (id % 65536 != 0x1AF4) continue;
            long did = id / 65536;
            if (did != legacy_id && did != modern_id) continue;
            pci_write(slot, 4, pci_read(slot, 4) | 7);
            int have_msix = 0;
            if (pci_read(slot, 4) >> 16 & 16)
                for (long at = pci_r8(slot, 0x34) & 252, n = 0; at && n < 48; n++) {
                    long cid = pci_r8(slot, at), next = pci_r8(slot, at + 1) & 252;
                    if (cid == 0x11) have_msix = 1;
                    if (cid == 9) {
                        long type = pci_r8(slot, at + 3), bar = pci_r8(slot, at + 4);
                        long off = pci_read(slot, at + 8);
                        int io;
                        long base = bar < 6 ? bar_base(slot, bar, &io) : 0;
                        char *p = base && !io && base + off < 0x100000000L ? (char *)(base + off) : 0;
                        if (type == 1 && p) vio_common = p;
                        else if (type == 2 && p) { vio_notify = p; vio_mult = pci_read(slot, at + 16); }
                        else if (type == 3 && p) vio_isr = p;
                        else if (type == 4 && p) vio_cfg = p;
                    }
                    at = next;
                }
            (void)have_msix;   /* the legacy config is at 20 (virtio.c says why) */
            vio_cfg_off = 20;
            if (vio_common && vio_notify) { vio_modern = 1; return 0; }
            int io;
            long bar = bar_base(slot, 0, &io);
            if (io && bar) { vio_io = bar; return 0; }
            vio_common = vio_notify = vio_isr = vio_cfg = 0;
        }
    return -1;
}

static long vstatus(void) { return vio_modern ? mrd8(vio_common + 20) : l_inb(vio_io + 18); }
static void vstatus_set(long s)
{
    if (vio_modern) mwr8(vio_common + 20, s);
    else l_outb(vio_io + 18, s);
}

/* reset, negotiate (no device features), set queue q up, go */
static int vio_start(int q)
{
    vstatus_set(0);
    for (long i = 0; i < 1000000 && vstatus(); i++) ;
    vstatus_set(1);
    vstatus_set(3);
    if (vio_modern) {
        mwr32(vio_common + 0, 1);
        if (!(mrd32(vio_common + 4) & 1)) return -1;    /* no VERSION_1 */
        mwr32(vio_common + 8, 0);
        mwr32(vio_common + 12, 0);
        mwr32(vio_common + 8, 1);
        mwr32(vio_common + 12, 1);
        vstatus_set(11);
        if (!(vstatus() & 8)) return -1;
        mwr16(vio_common + 22, q);
        vio_qsz = mrd16(vio_common + 24);
    } else {
        l_outl(vio_io + 4, 0);
        l_outw(vio_io + 14, q);
        vio_qsz = l_inw(vio_io + 12);
    }
    if (vio_qsz <= 0 || vio_qsz > 1024) return -1;
    long dsz = vio_qsz * 16 + vio_qsz * 2 + 6;
    vio_avail = (unsigned short *)(QUEUE + vio_qsz * 16);
    vio_usedf = (unsigned short *)(QUEUE + (dsz + 4095) / 4096 * 4096);
    memset((char *)QUEUE, 0, (long)((char *)vio_usedf - QUEUE) + vio_qsz * 8 + 6);
    vio_last_used = 0;
    if (vio_modern) {
        mwr64(vio_common + 32, QUEUE);
        mwr64(vio_common + 40, (long)vio_avail);
        mwr64(vio_common + 48, (long)vio_usedf);
        vio_noff = mrd16(vio_common + 30);
        mwr16(vio_common + 28, 1);
    } else
        l_outl(vio_io + 8, QUEUE / 4096);
    vstatus_set(vstatus() | 4);
    return 0;
}

static void vio_kick(int q)
{
    if (vio_modern) mwr16(vio_notify + vio_noff * vio_mult, q);
    else l_outw(vio_io + 16, q);
}

/* wait for the one chain posted; 0 = it completed */
static int vio_wait(void)
{
    for (long i = 0; vio_usedf[1] == vio_last_used; i++)
        if (i > 100000000L) return -1;          /* the device is gone (bounded) */
    vio_last_used = (vio_last_used + 1) % 65536;   /* the device's index is 16 bits */
    if (vio_modern) { if (vio_isr) mrd8(vio_isr); }
    else l_inb(vio_io + 19);
    return 0;
}

static long vio_cfg_read(long off, int size)
{
    if (vio_modern) {
        if (!vio_cfg) return 0;
        if (size == 1) return mrd8(vio_cfg + off);
        if (size == 2) return mrd16(vio_cfg + off);
        if (size == 8) return mrd32(vio_cfg + off) + mrd32(vio_cfg + off + 4) * 4294967296L;
        return mrd32(vio_cfg + off);
    }
    long at = vio_io + vio_cfg_off + off;
    if (size == 1) return l_inb(at);
    if (size == 2) return l_inw(at);
    if (size == 8) return (l_inl(at) & 0xFFFFFFFFL) + (l_inl(at + 4) & 0xFFFFFFFFL) * 4294967296L;
    return l_inl(at) & 0xFFFFFFFFL;
}

static int blk_init(void)
{
    if (vio_find(0x1001, 0x1042) < 0) return -1;
    if (vio_start(0) < 0) return -1;
    vio_blocks = vio_cfg_read(0, 8) / 8;
    return vio_blocks > 0 ? 0 : -1;
}

static int blk_io(long devblk, int wr)
{
    vio_hdr[0] = wr ? 1 : 0;
    vio_hdr[1] = devblk * 8;
    vio_statusb = (unsigned char)-1;
    vdesc_set(0, (long)vio_hdr, 16, VD_NEXT, 1);
    vdesc_set(1, (long)vio_buf, 4096, VD_NEXT + (wr ? 0 : VD_WRITE), 2);
    vdesc_set(2, (long)&vio_statusb, 1, VD_WRITE, 0);
    vio_avail[2 + vio_avail[1] % vio_qsz] = 0;
    vio_avail[1]++;
    vio_kick(0);
    if (vio_wait()) return -1;
    return vio_statusb == 0 ? 0 : -1;
}

static int scsi_init(void);             /* below the slots: see scsi_io */
static int scsi_io(long devblk, int wr);

static int vio_init(void)
{
    if (blk_init() == 0) { vio_scsi = 0; return 0; }
    if (scsi_init() == 0) { vio_scsi = 1; return 0; }
    return -1;
}

/* one block of the TFS partition in or out (vio_buf); 0 = well */
static int disk_io(long blk, int wr)
{
    long devblk = part_lba / 8 + blk;
    if (devblk < 0 || devblk >= vio_blocks) return -1;
    return vio_scsi ? scsi_io(devblk, wr) : blk_io(devblk, wr);
}

static int bread(long blk, long *w)
{
    if (disk_io(blk, 0)) return 0;
    memcpy(w, vio_buf, 4096);
    return 1;
}

static int bwrite(long blk, long *w)
{
    memcpy(vio_buf, w, 4096);
    return disk_io(blk, 1) == 0;
}

/* ---- the slots (os/boot/boot.c's rules, without the menu) ---- */

static long *slot(long s) { return bb + BB_SLOT + s * BB_SLOTW; }

static void set_active(long s)
{
    long *sl = slot(s);
    bb[BB_ACTIVE] = s;
    bb[BB_START] = sl[SL_START];
    bb[BB_BLOCKS] = sl[SL_BLOCKS];
    bb[BB_WORDS] = sl[SL_WORDS];
    bb[BB_LOAD] = sl[SL_LOAD];
    bb[BB_ENTRY] = sl[SL_ENTRY];
}

static int write_bb(void) { return bwrite(0, bb); }

static void say_slot(long s, char *m)
{
    cputs("  slot ");
    cputc('A' + s);
    cputs(m);
}

/* little-endian fields of the staged file */
static long le(long off, int n)
{
    unsigned char *p = (unsigned char *)(STAGE + off);
    long v = 0;
    for (int i = n - 1; i >= 0; i--) v = v * 256 + p[i];
    return v;
}

/* load slot s: read its ELF, check the sum, put each PT_LOAD at
 * its physical address; the entry (physical) or 0 */
static long load(long s)
{
    long *sl = slot(s);
    long words = sl[SL_WORDS], nb = (words + BW - 1) / BW;
    if (words <= 0 || nb > sl[SL_BLOCKS] || STAGE + nb * 4096 > STAGE_END) return 0;
    for (long k = 0; k < nb; k++) {
        if (disk_io(sl[SL_START] + k, 0)) return 0;
        memcpy((char *)(STAGE + k * 4096), vio_buf, 4096);
    }
    long ab[2] = { 0, 0 };
    boot_sum_step(ab, (long *)STAGE, words);
    if (boot_sum_end(ab) != sl[SL_SUM]) return 0;
    unsigned char *h = (unsigned char *)STAGE;
    if (h[0] != 127 || h[1] != 'E' || h[2] != 'L' || h[3] != 'F' || h[4] != 2 || h[5] != 1 ||
        le(18, 2) != 62 || le(16, 2) != 2) { cputs("  not an x86-64 ELF executable\r\n"); return 0; }
    long phoff = le(32, 8), phsz = le(54, 2), phnum = le(56, 2), size = words * 8;
    for (long i = 0; i < phnum; i++) {
        long o = phoff + i * phsz;
        if (o + 56 > size || le(o, 4) != 1) continue;           /* PT_LOAD only */
        long off = le(o + 8, 8), pa = le(o + 24, 8), fsz = le(o + 32, 8), msz = le(o + 40, 8);
        if (pa < 1048576 || msz < fsz || off + fsz > size || pa + msz > memtop) return 0;
        memcpy((char *)pa, (char *)(STAGE + off), fsz);
        memset((char *)(pa + fsz), 0, msz - fsz);
    }
    long entry = le(24, 8) - RAM_BASE;          /* the ELF's entry is the kernel VA */
    return entry >= 1048576 ? entry : 0;
}

/* ---- the virtio-scsi kind (disk.c's, in the loader's terms):
 * target 0, LUN 0 on the request queue (2); READ(10)/WRITE(10),
 * READ CAPACITY(10), TEST UNIT READY, REQUEST SENSE after a
 * check condition (the sense itself is dropped: the loader only
 * needs the block). One command at a time in vio_buf. ---- */
#define SCDB 32
#define SSENSE 96
#define SREQLEN (8 + 8 + 3 + SCDB)
#define SRESPLEN (4 + 4 + 2 + 1 + 1 + SSENSE)

static unsigned char sreq[SREQLEN], sresp[SRESPLEN], ssense[SSENSE];
static long ssec = 512, snext_id = 1;

static long sbe32(unsigned char *p) { return ((long)p[0] << 24) + (p[1] << 16) + (p[2] << 8) + p[3]; }
static void sput32(unsigned char *p, long v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void sput16(unsigned char *p, long v) { p[0] = v >> 8; p[1] = v; }

static int scsi_cmd(unsigned char *cdb, long cdblen, char *buf, long dlen, int wr)
{
    memset(sreq, 0, sizeof sreq);
    memset(sresp, 0, sizeof sresp);
    sreq[0] = 1;
    sreq[2] = 0x40;
    long id = snext_id++;
    memcpy(sreq + 8, (char *)&id, 8);
    for (long i = 0; i < cdblen && i < SCDB; i++) sreq[19 + i] = cdb[i];
    int n = 0;
    vdesc_set(n, (long)sreq, SREQLEN, VD_NEXT, n + 1); n++;
    if (dlen && wr) { vdesc_set(n, (long)buf, dlen, VD_NEXT, n + 1); n++; }
    vdesc_set(n, (long)sresp, SRESPLEN, VD_WRITE + (dlen && !wr ? VD_NEXT : 0), n + 1); n++;
    if (dlen && !wr) { vdesc_set(n, (long)buf, dlen, VD_WRITE, 0); n++; }
    vio_avail[2 + vio_avail[1] % vio_qsz] = 0;
    vio_avail[1]++;
    vio_kick(2);
    if (vio_wait()) return -1;
    if (sresp[11] != 0) return -1;
    if (sresp[10] == 0) return 0;
    if (sresp[10] == 2) {
        long n32;
        memcpy((char *)&n32, sresp, 4);
        n32 &= 0xFFFFFFFFL;
        if (n32 > SSENSE) n32 = SSENSE;
        memcpy(ssense, sresp + 12, n32);
        if (n32 == 0) {
            unsigned char c[6] = { 0x03, 0, 0, 0, SSENSE, 0 };
            static int in_sense;
            if (!in_sense) {
                in_sense = 1;
                scsi_cmd(c, 6, (char *)ssense, SSENSE, 0);
                in_sense = 0;
            }
        }
    }
    return -1;
}

static int scsi_init(void)
{
    if (vio_find(0x1004, 0x1048) < 0) return -1;
    if (vio_start(2) < 0) return -1;
    unsigned char tur[6] = { 0, 0, 0, 0, 0, 0 };
    int ok = 0;
    for (int i = 0; i < 10 && !ok; i++) ok = scsi_cmd(tur, 6, 0, 0, 0) == 0;
    if (!ok) return -1;
    static unsigned char cap[8];
    unsigned char rc[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (scsi_cmd(rc, 10, (char *)cap, 8, 0) < 0) return -1;
    long last = sbe32(cap), sz = sbe32(cap + 4);
    if (sz <= 0 || 4096 % sz || last < 0 || last == 0xFFFFFFFFL) return -1;
    ssec = sz;
    vio_blocks = (last + 1) / (4096 / ssec);
    return vio_blocks > 0 ? 0 : -1;
}

static int scsi_io(long devblk, int wr)
{
    unsigned char c[10];
    memset(c, 0, sizeof c);
    c[0] = wr ? 0x2A : 0x28;
    sput32(c + 2, devblk * (4096 / ssec));
    sput16(c + 7, 4096 / ssec);
    return scsi_cmd(c, 10, vio_buf, 4096, wr);
}

/* ---- the Multiboot information the kernel's entry reads ---- */

static void mb_build(void)
{
    memset((char *)MB_ADDR, 0, 4096);
    long n = u32at(MAILBOX + 32), mlen = 0;
    memtop = 0;
    for (long i = 0; i < n && i < 20; i++) {
        char *e = (char *)(MAILBOX + 36 + i * 24), *m = (char *)(MB_MMAP + mlen);
        put32((long)m, 20);
        memcpy(m + 4, e, 20);
        mlen += 24;
        long base, len;
        memcpy((char *)&base, e, 8);
        memcpy((char *)&len, e + 8, 8);
        if (u32at((long)e + 16) == 1 && base <= 1048576 && base + len > memtop) memtop = base + len;
    }
    if (memtop < 32L * 1024 * 1024) fail("not enough memory (no E820 map?)");
    put32(MB_ADDR, 1 + 4 + 64);                          /* mem, cmdline, mmap */
    put32(MB_ADDR + 4, 640);
    put32(MB_ADDR + 8, (memtop - 1048576) / 1024);
    put32(MB_ADDR + 16, MB_CMDLN);
    *(char *)MB_CMDLN = 0;                               /* no boot arguments */
    put32(MB_ADDR + 44, mlen);
    put32(MB_ADDR + 48, MB_MMAP);
}

void loader_main(void)
{
    for (char *p = _edata; p < _end; p++) *p = 0;       /* the bss */
    part_lba = u32at(MAILBOX + 4);
    cputs("trinix x86-64 loader\r\n");
    mb_build();
    if (vio_init() < 0) fail("no virtio disk");
    if (!bread(0, bb)) fail("disk error");
    if (bb[0] != BB_MAGIC) fail("no boot block on the disk");
    if (bb[BB_VER] != BB_VERSION) fail("no kernel slots on this disk (an old binary TFS: make a new one)");
    if (bb[BB_ACTIVE] != 1) bb[BB_ACTIVE] = 0;

    memset(BI, 0, (long)sizeof(struct bootinfo));
    BI->magic = BI_MAGIC;
    BI->version = BI_VERSION;
    BI->size = sizeof(struct bootinfo);
    BI->firmware = 100;
    BI->memsz = memtop;
    BI->disk_blocks = vio_blocks - part_lba / 8;
    BI->bootfmt = BB_VERSION;
    BI->slot = -1;
    BI->maxtries = bb[BB_MAXTRIES];

    long act = bb[BB_ACTIVE], s = act;
    if (slot(act)[SL_STATE] == SLOT_TRIAL) {
        if (bb[BB_TRIES] >= bb[BB_MAXTRIES]) {
            say_slot(act, ": ");
            cputn(bb[BB_TRIES]);
            cputs(" boots without a good start; back to slot ");
            cputc('A' + 1 - act);
            cputs("\r\n");
            slot(act)[SL_STATE] = SLOT_BAD;
            BI->fallback = BI_FB_TRIES;
            BI->failed = act;
            s = 1 - act;
            set_active(s);
            bb[BB_TRIES] = 0;
            if (!write_bb()) fail("disk error");
        } else {
            bb[BB_TRIES] = bb[BB_TRIES] + 1;
            if (!write_bb()) fail("disk error");
            BI->tries = bb[BB_TRIES];
            say_slot(act, ": new kernel, try ");
            cputn(bb[BB_TRIES]);
            cputs(" of ");
            cputn(bb[BB_MAXTRIES]);
            cputs("\r\n");
        }
    }
    long entry = load(s);
    if (!entry) {
        say_slot(s, slot(s)[SL_WORDS] > 0 ? ": checksum mismatch, or it cannot be loaded\r\n" : ": empty\r\n");
        if (slot(s)[SL_WORDS] > 0) slot(s)[SL_STATE] = SLOT_BAD;
        if (bb[BB_ACTIVE] == s) { set_active(1 - s); bb[BB_TRIES] = 0; }
        write_bb();
        if (BI->fallback) fail("no other kernel to boot");
        BI->fallback = BI_FB_SUM;
        BI->failed = s;
        BI->tries = 0;
        s = 1 - s;
        entry = load(s);
        if (!entry) { say_slot(s, ": "); fail("cannot be loaded either: no kernel to boot"); }
        say_slot(s, ": booting it instead\r\n");
    }
    long *sl = slot(s);
    BI->active = bb[BB_ACTIVE];
    BI->slot = s;
    BI->gen = sl[SL_GEN];
    BI->kwords = sl[SL_WORDS];
    BI->ksum = sl[SL_SUM];
    for (int k = 0; k < SL_BUILDN - 1 && sl[SL_BUILD + k]; k++) BI->build[k] = (char)sl[SL_BUILD + k];
    say_slot(s, ": kernel loaded\r\n");
    l_handoff(entry, MB_ADDR);
}
