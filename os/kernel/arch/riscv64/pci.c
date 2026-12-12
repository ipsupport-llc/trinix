/* PCIe enumeration and memory BAR assignment. The scan logic is apart
 * from config-space access: the generic ECAM host below is one driver;
 * a board host (JH7110) supplies the same operations plus link bring-up. */
#include "../../kernel.h"
#ifdef __riscv
#include <errno.h>
#include "board.h"

#define PCI_CMD       0x04
#define PCI_CMD_MEM   2U
#define PCI_CMD_MASTER 4U
#define PCI_HDR       0x0c
#define PCI_BAR0      0x10
#define PCI_BUSSES    0x18
#define PCI_MEMWIN    0x20

#define PCI_HDR_TYPE(v) (((v) >> 16) & 0xff)
#define PCI_MULTI(v)  (PCI_HDR_TYPE(v) & 0x80)
#define PCI_TYPE(v)   (PCI_HDR_TYPE(v) & 0x7f)

struct pci_host_ops {
    unsigned int (*read)(int bdf, int reg);
    void (*write)(int bdf, int reg, unsigned int value);
    int (*link)(void);
};

#define PCI_MAX_FUNCS 64
struct pci_func {
    int domain, bdf;                    /* domain: 0 pcie0 (or an ECAM host), 1 the JH7110's pcie1 */
    unsigned int id, classcode;
    unsigned long bar[6], barsize[6];
};
static struct pci_func pci_funcs[PCI_MAX_FUNCS];
static int npci_funcs;

static long ecam_va, ecam_size;        /* the host being reached now (use_domain) */
static long ecam_va_d[2], ecam_size_d[2];
static int cur_domain;

static void use_domain(int d)
{
    cur_domain = d;
    ecam_va = ecam_va_d[d];
    ecam_size = ecam_size_d[d];
}
static unsigned int mmio_slots;
static long mem32_cur, mem32_end, mem64_cur, mem64_end;
static int xhci_bdf = -1;
static long xhci_bar;
static int pci_next_bus;

static int bdf(int bus, int dev, int fun) { return (bus << 8) | (dev << 3) | fun; }
static int bdf_bus(int x) { return x >> 8; }
static int bdf_dev(int x) { return (x >> 3) & 31; }
static int bdf_fun(int x) { return x & 7; }

static long ecam_addr(int x, int reg)
{
    if (!ecam_va || (reg & 3) || reg < 0 || reg >= 4096) return 0;
    long off = ((long)bdf_bus(x) << 20) | ((long)bdf_dev(x) << 15) |
               ((long)bdf_fun(x) << 12) | reg;
    return off < ecam_size ? ecam_va + off : 0;
}

static unsigned int ecam_read(int x, int reg)
{
    long addr = ecam_addr(x, reg);
    return addr ? rv_mmio_read(addr) : 0xffffffffU;
}

static void ecam_write(int x, int reg, unsigned int value)
{
    long addr = ecam_addr(x, reg);
    if (addr) rv_mmio_write(addr, value);
}

/* PLDA erratum and root-complex hiding: downstream buses have device 0
 * only, and the root port's own BARs are its bridge registers, not PCI
 * memory BARs. The ECAM layout itself is the standard one. */
static unsigned int jh_read(int x, int reg)
{
    if (!bdf_bus(x) && !bdf_dev(x) && !bdf_fun(x) && (reg == PCI_BAR0 || reg == PCI_BAR0 + 4))
        return 0;
    if (bdf_bus(x) && bdf_dev(x)) return 0xffffffffU;
    return ecam_read(x, reg);
}

static void jh_write(int x, int reg, unsigned int value)
{
    if (!bdf_bus(x) && !bdf_dev(x) && !bdf_fun(x) && (reg == PCI_BAR0 || reg == PCI_BAR0 + 4))
        return;
    if (bdf_bus(x) && bdf_dev(x)) return;
    ecam_write(x, reg, value);
}

static int ecam_link(void) { return 0; }

static unsigned long align_up(unsigned long v, unsigned long a)
{
    return (v + a - 1) & ~(a - 1);
}

/* Allocate from the 32-bit window when either kind of BAR can live
 * there; only a 64-bit BAR may go to the 64-bit window. */
static long bar_alloc(int is64, unsigned long size)
{
    unsigned long cur, end;
    if (mem32_cur && size < 0x100000000UL) {
        cur = align_up((unsigned long)mem32_cur, size);
        end = (unsigned long)mem32_end;
        if (cur < end && size <= end - cur) {
            mem32_cur = (long)(cur + size);
            return (long)cur;
        }
    }
    if (!is64 || !mem64_cur) return 0;
    cur = align_up((unsigned long)mem64_cur, size);
    end = (unsigned long)mem64_end;
    if (cur >= end || size > end - cur) return 0;
    mem64_cur = (long)(cur + size);
    return (long)cur;
}

/* Size and assign one memory BAR. I/O BARs are left disabled: the
 * devices this kernel uses have memory BARs, and QEMU's xHCI is one.
 * Return the assigned address (0 when the BAR stays unused) and its size. */
static long assign_bar(const struct pci_host_ops *ops, int x, int index, unsigned long *sizeout)
{
    int reg = PCI_BAR0 + index * 4;
    *sizeout = 0;
    unsigned int orig = ops->read(x, reg);
    if (orig & 1) return 0;                 /* I/O space */
    int type = (orig >> 1) & 3;
    if (type == 1) return 0;                /* below 1 MiB: not used */
    int is64 = type == 2;
    ops->write(x, reg, 0xffffffffU);
    unsigned int masklo = ops->read(x, reg);
    unsigned int maskhi = 0;
    if (is64) {
        ops->write(x, reg + 4, 0xffffffffU);
        maskhi = ops->read(x, reg + 4);
    }
    /* a 32-bit BAR's size bits stop at bit 31: the upper half is all ones */
    unsigned long mask = (is64 ? (unsigned long)maskhi << 32 : 0xffffffff00000000UL) | (masklo & 0xfffffff0U);
    if (!(masklo & 0xfffffff0U) && !maskhi) mask = 0;   /* not implemented */
    if (!mask) {
        ops->write(x, reg, orig);
        return 0;
    }
    unsigned long size = ~mask + 1;
    if (size < 4096 || size >= (1UL << 40)) {
        ops->write(x, reg, orig);
        if (is64) ops->write(x, reg + 4, 0);
        return 0;
    }
    long addr = bar_alloc(is64, size);
    if (!addr) {
        kprintf("pci %02x:%02x.%d: no memory window for BAR%d (%lx bytes)\n",
                bdf_bus(x), bdf_dev(x), bdf_fun(x), index, size);
        ops->write(x, reg, orig);
        if (is64) ops->write(x, reg + 4, 0);
        return 0;
    }
    ops->write(x, reg, (unsigned int)addr);
    if (is64) ops->write(x, reg + 4, (unsigned int)((unsigned long)addr >> 32));
    unsigned int classreg = ops->read(x, 8);
    if ((classreg >> 8) == 0x0c0330U && xhci_bdf < 0) {
        xhci_bdf = x;
        xhci_bar = addr;
    }
    *sizeout = size;
    return addr;
}

static void enable_device(const struct pci_host_ops *ops, int x)
{
    ops->write(x, PCI_CMD, ops->read(x, PCI_CMD) | PCI_CMD_MEM | PCI_CMD_MASTER);
}

static void scan_bus(const struct pci_host_ops *ops, int bus);

/* PCI-to-PCI bridges: number the downstream bus, scan it, then publish
 * the memory window that the scan allocated below the bridge. */
static void scan_bridge(const struct pci_host_ops *ops, int x, int *next_bus)
{
    if (*next_bus >= 255) return;
    int bus = bdf_bus(x), secondary = ++*next_bus;
    long before32 = mem32_cur;
    unsigned int buses = ops->read(x, PCI_BUSSES);
    buses &= 0xff000000U;
    buses |= (unsigned int)bus | ((unsigned int)secondary << 8) | (0xffU << 16);
    ops->write(x, PCI_BUSSES, buses);
    scan_bus(ops, secondary);
    buses = (buses & 0xff00ffffU) | ((unsigned int)*next_bus << 16);
    ops->write(x, PCI_BUSSES, buses);

    unsigned int win = 0xfff00000U;       /* base above limit: empty */
    if (mem32_cur != before32) {
        unsigned long base = ((unsigned long)before32 >> 16) & 0xfff0U;
        unsigned long limit = (((unsigned long)mem32_cur - 1) >> 16) & 0xfff0U;
        win = (unsigned int)base | ((unsigned int)limit << 16);
    }
    ops->write(x, PCI_MEMWIN, win);
    enable_device(ops, x);
}

static int record_function(int x, unsigned int id, unsigned int cl)
{
    if (npci_funcs >= PCI_MAX_FUNCS) return -1;
    struct pci_func *f = &pci_funcs[npci_funcs];
    kmemset((char *)f, 0, sizeof *f);
    f->domain = cur_domain;
    f->bdf = x;
    f->id = id;
    f->classcode = cl >> 8;
    return npci_funcs++;
}

static void scan_function(const struct pci_host_ops *ops, int x, int *next_bus)
{
    unsigned int id = ops->read(x, 0);
    if ((id & 0xffffU) == 0xffffU || !(id & 0xffffU) || id == 0xffffffffU) return;
    unsigned int cl = ops->read(x, 8), hdr = ops->read(x, PCI_HDR);
    int rec = record_function(x, id, cl);
    kprintf("pci %02x:%02x.%d %04x:%04x class %06x\n", bdf_bus(x), bdf_dev(x), bdf_fun(x),
            (int)(id & 0xffffU), (int)((id >> 16) & 0xffffU), (int)(cl >> 8));
    if (PCI_TYPE(hdr) == 1) {
        scan_bridge(ops, x, next_bus);
        return;
    }
    if (PCI_TYPE(hdr) != 0) return;
    int bars = PCI_TYPE(hdr) == 0 ? 6 : 2;
    for (int i = 0; i < bars; i++) {
        unsigned int orig = ops->read(x, PCI_BAR0 + i * 4);
        unsigned long size = 0;
        long addr = assign_bar(ops, x, i, &size);
        if (rec >= 0 && addr) {
            pci_funcs[rec].bar[i] = (unsigned long)addr;
            pci_funcs[rec].barsize[i] = size;
        }
        if (!orig) continue;
        if (!(orig & 1) && ((orig >> 1) & 3) == 2) i++;   /* a 64-bit BAR takes two slots */
    }
    enable_device(ops, x);
}

static void scan_bus(const struct pci_host_ops *ops, int bus)
{
    for (int dev = 0; dev < 32; dev++) {
        int x = bdf(bus, dev, 0);
        unsigned int id = ops->read(x, 0);
        if ((id & 0xffffU) == 0xffffU || !(id & 0xffffU) || id == 0xffffffffU) continue;
        unsigned int hdr = ops->read(x, PCI_HDR);
        scan_function(ops, x, &pci_next_bus);
        if (PCI_MULTI(hdr))
            for (int fun = 1; fun < 8; fun++) scan_function(ops, bdf(bus, dev, fun), &pci_next_bus);
    }
}

/* Drivers that take a PCI function by its class (base, sub, interface)
 * when a host's scan finds one: the place to add one. The xHCI is the
 * USB stack's own (usb.c asks for it), the display's likewise. */
struct pci_driver {
    unsigned int classcode;
    const char *name;
    int (*attach)(int domain, long bar0, long size0);
};
static const struct pci_driver pci_drivers[] = {
    { 0x010802U, "nvme", rv_nvme_attach },          /* nvme.c: NVM Express */
};

static void attach_drivers(int d)
{
    for (int i = 0; i < npci_funcs; i++) {
        struct pci_func *f = &pci_funcs[i];
        if (f->domain != d) continue;
        for (int k = 0; k < (int)(sizeof pci_drivers / sizeof pci_drivers[0]); k++)
            if (pci_drivers[k].classcode == f->classcode) {
                int r = pci_drivers[k].attach(d, (long)f->bar[0], (long)f->barsize[0]);
                if (r < 0) kprintf("pci %02x:%02x.%d: %s: error %d\n", bdf_bus(f->bdf), bdf_dev(f->bdf),
                                   bdf_fun(f->bdf), pci_drivers[k].name, -r);
            }
    }
}

static int pci_scan(const struct pci_host_ops *ops)
{
    if (ops->link && ops->link() < 0) return -EIO;
    pci_next_bus = 0;
    scan_bus(ops, 0);
    attach_drivers(cur_domain);
    return 0;
}

/* Map an assigned memory BAR. The entries are contiguous megapages;
 * mmio_slots is the allocation bitmap of the small dynamic area. */
long rv_pci_mmio_map(long pa, long size)
{
    if (pa <= 0 || size <= 0) return 0;
    long first = pa / RV_MEGAPAGE, last = (pa + size - 1) / RV_MEGAPAGE;
    int count = (int)(last - first + 1);
    if (count > RV_PCI_MMIO_NSLOT) return 0;
    for (int start = 0; start + count <= RV_PCI_MMIO_NSLOT; start++) {
        unsigned int mask = count == 32 ? 0xffffffffU : ((1U << count) - 1) << start;
        if (mmio_slots & mask) continue;
        long va = rv_io_map(RV_PCI_MMIO_SLOT + start, pa, size);
        if (!va) return 0;
        mmio_slots |= mask;
        return va;
    }
    return 0;
}


void rv_proc_pci(void)
{
    for (int i = 0; i < npci_funcs; i++) {
        struct pci_func *f = &pci_funcs[i];
        procfs_put("bdf=");
        procfs_puthex(bdf_bus(f->bdf), 2); procfs_put(":");
        procfs_puthex(bdf_dev(f->bdf), 2); procfs_put(".");
        procfs_puthex(bdf_fun(f->bdf), 1);
        procfs_put(" id="); procfs_puthex(f->id & 0xffffU, 4); procfs_put(":");
        procfs_puthex((f->id >> 16) & 0xffffU, 4);
        procfs_put(" class="); procfs_puthex(f->classcode, 6);
        for (int b = 0; b < 6; b++)
            if (f->bar[b]) {
                procfs_put(" bar"); procfs_putn(b); procfs_put("=");
                procfs_puthex((long)f->bar[b], 1); procfs_put("/");
                procfs_puthex((long)f->barsize[b], 1);
            }
        procfs_put("\n");
    }
}

long rv_pci_xhci(void) { return xhci_bar; }
static const struct pci_host_ops *pci_ops;   /* the host's, once scanned */

/* The PLDA host (JH7110): INTA..INTD are bits 24..27 of its local
 * interrupt status and mask (Linux pcie-plda's ISTATUS_LOCAL, IMASK_LOCAL),
 * on the host's own PLIC interrupt */
#define PLDA_IMASK_LOCAL   0x180
#define PLDA_ISTATUS_LOCAL 0x184
#define PLDA_INTX          (15U << 24)

/* The PLIC interrupt of the xHCI function's INTx pin, -1 when there is
 * none to use (no pin, no map entry): then hart 0's tick polls */
int rv_pci_xhci_irq(void)
{
    if (xhci_bdf < 0) return -1;
    const struct pci_host_ops *ops = pci_ops;
    if (!ops) return -1;
    int pin = (int)((ops->read(xhci_bdf, 0x3c) >> 8) & 0xff);
    if (pin < 1 || pin > 4) return -1;
    if (rv_hw.pc.pcie_cfg) {               /* PLDA: INTx behind the host's interrupt */
        if (rv_hw.pc.pci_irq <= 0) return -1;
        long apb = rv_device_va(RV_PCIE_APB_SLOT, rv_hw.pc.pcie_apb);
        *(volatile unsigned int *)(apb + PLDA_ISTATUS_LOCAL) = PLDA_INTX;
        *(volatile unsigned int *)(apb + PLDA_IMASK_LOCAL) |= PLDA_INTX;
        rv_io_fence();
        return rv_hw.pc.pci_irq;
    }
    if (!rv_hw.pc.pci_intmap) return -1;
    /* an entry: child address (3 cells), pin, the PLIC's phandle, its interrupt */
    unsigned int hi = ((unsigned int)bdf_bus(xhci_bdf) << 16 | (unsigned int)bdf_dev(xhci_bdf) << 11 |
                       (unsigned int)bdf_fun(xhci_bdf) << 8) & rv_hw.pc.pci_intmap_mask[0];
    unsigned int want = (unsigned int)pin & rv_hw.pc.pci_intmap_mask[3];
    const unsigned char *m = rv_hw.pc.pci_intmap;
    for (long i = 0; i + 24 <= rv_hw.pc.pci_intmap_len; i += 24) {
        unsigned int c0 = (unsigned int)(m[i] << 24 | m[i + 1] << 16 | m[i + 2] << 8 | m[i + 3]);
        unsigned int cp = (unsigned int)(m[i + 12] << 24 | m[i + 13] << 16 | m[i + 14] << 8 | m[i + 15]);
        if (c0 == hi && cp == want)
            return m[i + 20] << 24 | m[i + 21] << 16 | m[i + 22] << 8 | m[i + 23];
    }
    return -1;
}

/* after the device's own status: the PLDA host's INTx bits */
void rv_pci_intx_ack(void)
{
    if (!rv_hw.pc.pcie_cfg) return;
    long apb = rv_device_va(RV_PCIE_APB_SLOT, rv_hw.pc.pcie_apb);
    *(volatile unsigned int *)(apb + PLDA_ISTATUS_LOCAL) = PLDA_INTX;
    rv_io_fence();
}

static long pci_init_once(void);

/* memory BAR bar of the first function with this vendor:device id
 * (vendor in the low half), as assigned; 0 when there is none */
long rv_pci_bar(unsigned int id, int bar, long *size)
{
    for (int i = 0; i < npci_funcs; i++)
        if (!pci_funcs[i].domain && pci_funcs[i].id == id && bar >= 0 && bar < 6 && pci_funcs[i].bar[bar]) {
            if (size) *size = (long)pci_funcs[i].barsize[bar];
            return (long)pci_funcs[i].bar[bar];
        }
    return 0;
}

/* scan the PCI host once; later calls return the first result (the USB
 * stack and the display both ask) */
long rv_pci_init(void)
{
    static int done;
    static long result;
    if (done) return result;
    done = 1;
    result = pci_init_once();
    return result;
}

static const struct pci_host_ops ecam_ops = { ecam_read, ecam_write, ecam_link };
static const struct pci_host_ops jh_ops = { jh_read, jh_write, ecam_link };

/* bring up and scan the host in rv_hw.pc as domain d: its ECAM in
 * slots of its own (pcie0's at RV_PCI_ECAM_SLOT, pcie1's 64 after) */
static long scan_host(int d)
{
    const struct pci_host_ops *ops = &ecam_ops;
    long room = (d || rv_hw.jh7110 ? 64 : 128) * RV_MEGAPAGE;   /* the JH7110's two share the 128 slots */
    if (!rv_hw.pc.pci_ecam || !rv_hw.pc.pci_ecam_size) return -ENODEV;
    if (rv_hw.pc.pci_ecam_size > room) return -EINVAL;
    if (rv_hw.pc.pcie_cfg) {
        long rc = rv_jh7110_pcie_start();
        if (rc < 0) return rc;
        ops = &jh_ops;
    }
    ecam_va_d[d] = rv_io_map(RV_PCI_ECAM_SLOT + (d ? 64 : 0), rv_hw.pc.pci_ecam, rv_hw.pc.pci_ecam_size);
    if (!ecam_va_d[d]) return -ENOMEM;
    ecam_size_d[d] = rv_hw.pc.pci_ecam_size;
    use_domain(d);
    mem32_cur = rv_hw.pc.pci_mem32;
    mem32_end = rv_hw.pc.pci_mem32 ? rv_hw.pc.pci_mem32 + rv_hw.pc.pci_mem32_size : 0;
    mem64_cur = rv_hw.pc.pci_mem64;
    mem64_end = rv_hw.pc.pci_mem64 ? rv_hw.pc.pci_mem64 + rv_hw.pc.pci_mem64_size : 0;
    if (!mem32_cur && !mem64_cur) return -ENOMEM;
    if (!d) pci_ops = ops;
    return pci_scan(ops);
}

static long pci_init_once(void)
{
    return scan_host(0);
}

/* pcie1, the VisionFive 2's M.2 slot, once: after pcie0 (its fixed
 * slots and its scan), through rv_hw.pc1 put in rv_hw.pc's place for the
 * duration; config access then goes back to pcie0 (the xHCI's) */
long rv_pci_init1(void)
{
    static int done;
    static long result = -ENODEV;
    if (done) return result;
    done = 1;
    if (!rv_hw.jh7110 || !rv_hw.pc1.pcie_cfg) return result;
    rv_pci_init();
    struct rv_pcie_hw keep = rv_hw.pc;
    rv_hw.pc = rv_hw.pc1;
    result = scan_host(1);
    rv_hw.pc1 = rv_hw.pc;
    rv_hw.pc = keep;
    use_domain(0);
    return result;
}

/* the first function of this class (base, sub, interface: 0x010802 is
 * NVMe) in domain d: its memory BAR bar and that BAR's size; 0 none */
long rv_pci_class_bar(int d, unsigned int classcode, int bar, long *size)
{
    for (int i = 0; i < npci_funcs; i++)
        if (pci_funcs[i].domain == d && pci_funcs[i].classcode == classcode && bar >= 0 && bar < 6 &&
            pci_funcs[i].bar[bar]) {
            if (size) *size = (long)pci_funcs[i].barsize[bar];
            return (long)pci_funcs[i].bar[bar];
        }
    return 0;
}

#endif
