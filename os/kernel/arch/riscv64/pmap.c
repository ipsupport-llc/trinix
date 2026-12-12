/* pmap.c - Sv39 page tables for riscv64 (trivm's is arch/trivm/pmap.c;
 * docs/ARCH-PORT.md "The RV64 boot path").
 *
 * Every address space identity-maps RAM with kernel-only 1 GiB pages.
 * root[0] holds the user tables for [0, USTACK_TOP) and, on trivm,
 * the 2 MiB device page at USTACK_TOP. Boards use a shared supervisor
 * I/O table above the RAM mapping. The kernel's own table has the
 * same RAM and device mappings without the user pages. */
#include "../../kernel.h"

#ifdef __riscv
#include "board.h"

#define PTE_V 1L
#define PTE_R 2L
#define PTE_W 4L
#define PTE_X 8L
#define PTE_U 16L
#define PTE_G 32L
#define PTE_A 64L
#define PTE_D 128L
#define NPTE  512
#define DEV_L1 (IO_BASE / (2L * 1024 * 1024))   /* 128: the device window's entry */

extern long rv_kroot[NPTE], rv_kl1[NPTE];
static long kpt;                                /* the kernel's table */

/* a PTE pointing at kernel physical address pa, and back */
static long mkpte(long pa, long flags) { return (pa + RAM_BASE) / 4096 * 1024 + flags; }
static long pte_pa(long pte) { return pte / 1024 * 4096 - RAM_BASE; }
static long *table(long pte) { return (long *)P2V(pte_pa(pte)); }
static int valid(long pte) { return pte % 2 != 0; }
static int leaf(long pte) { return pte / 2 % 8 != 0; }   /* R, W or X */

/* I/O uses a shared supervisor-only table on boards. Its virtual addresses
 * are well above user space even when the physical PLIC is below USTACK_TOP. */
extern long rv_board_io[NPTE];
#define KERN_RW (PTE_V | PTE_R | PTE_W | PTE_G | PTE_A | PTE_D)

static void kernel_parts(long *root, long *l1)
{
    root[0] = mkpte(V2P(l1), PTE_V);
    if (!rv_board) {
        root[2] = mkpte(0, KERN_RW | PTE_X);
        l1[DEV_L1] = mkpte(IO_BASE - RAM_BASE, KERN_RW);
        return;
    }
    for (long off = 0; off < rv_hw.memsz; off += RV_GIGAPAGE)
        root[(RAM_BASE + off) / RV_GIGAPAGE] = mkpte(off, KERN_RW | PTE_X);
    root[RV_IO_VA / RV_GIGAPAGE] = mkpte(V2P(rv_board_io), PTE_V);
}

/* entry.tas, before kmain: the kernel's table, then Sv39 on */
void rv_vm_init(void)
{
    if (rv_board) {
        long uart_page = rv_hw.uart / RV_MEGAPAGE * RV_MEGAPAGE;
        rv_board_io[0] = mkpte(uart_page - RAM_BASE, KERN_RW);
        if (rv_sd_card())             /* the root or a card beside another root */
            rv_board_io[RV_MMC_SLOT] = mkpte(rv_hw.mmc / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.trng)
            rv_board_io[RV_TRNG_SLOT] = mkpte(rv_hw.trng / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.trng_crg)
            rv_board_io[RV_STG_SLOT] = mkpte(rv_hw.trng_crg / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.wdt)
            rv_board_io[RV_WDT_SLOT] = mkpte(rv_hw.wdt / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.syscrg)
            rv_board_io[RV_SYSCRG_SLOT] = mkpte(rv_hw.syscrg / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.heartbeat_gpio)
            rv_board_io[RV_AON_GPIO_SLOT] = mkpte(rv_hw.heartbeat_gpio / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.ccache)
            rv_board_io[RV_CCACHE_SLOT] = mkpte(rv_hw.ccache / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
        if (rv_hw.plic_context >= 0) {
            rv_board_io[1] = mkpte(rv_hw.plic - RAM_BASE, KERN_RW);
            rv_board_io[2] = mkpte(rv_hw.plic + RV_MEGAPAGE - RAM_BASE, KERN_RW);
        }
    }
    kernel_parts(rv_kroot, rv_kl1);
    kpt = V2P(rv_kroot);
    arch_pt_load(kpt);
    if (rv_board) rv_board_mapped = 1;
}

/* Map a physically contiguous MMIO range into consecutive megapage
 * slots of the shared board I/O table; return its virtual address. */
long rv_io_map(int slot, long pa, long size)
{
    if (!rv_board || slot < 0 || pa < 0 || size <= 0) return 0;
    long first = pa / RV_MEGAPAGE;
    long last = (pa + size - 1) / RV_MEGAPAGE;
    long count = last - first + 1;
    if (slot + count > NPTE) return 0;
    for (long i = 0; i < count; i++)
        rv_board_io[slot + i] = mkpte((first + i) * RV_MEGAPAGE - RAM_BASE, KERN_RW);
    rv_sfence();
    return RV_IO_VA + slot * RV_MEGAPAGE + pa % RV_MEGAPAGE;
}

/* The virtual address of MMIO physical address pa: through any slot
 * that already maps its megapage, or a free slot of RV_DYN_SLOT.. for a
 * new one. 0 when the board has no free slot. */
long rv_io_va(long pa)
{
    if (!rv_board || pa <= 0) return 0;           /* 0: a lookup that found nothing */
    long pte = mkpte(pa / RV_MEGAPAGE * RV_MEGAPAGE - RAM_BASE, KERN_RW);
    for (int slot = 0; slot < RV_DYN_END; slot++)
        if (rv_board_io[slot] == pte) return RV_IO_VA + slot * RV_MEGAPAGE + pa % RV_MEGAPAGE;
    for (int slot = RV_DYN_SLOT; slot < RV_DYN_END; slot++)
        if (!valid(rv_board_io[slot])) return rv_io_map(slot, pa, 1);
    return 0;
}

/* satp for table pt: mode 8 (Sv39) in bits 63..60, so the value is
 * negative as a long; the table's page number below */
static long satp_of(long pt) { return (long)(8UL << 60) + (pt + RAM_BASE) / 4096; }

/* a new address space may hold code another hart (or this one) put in
 * recycled frames: exec, fork, a migration all come through here */
void arch_pt_load(long pt) { rv_set_satp(satp_of(pt)); rv_fence_i(); }

/* a started hart (entry.tas ap_entry): the kernel's table, as hart 0 made it */
void rv_vm_ap(void) { arch_pt_load(kpt); }

long arch_pt_current(void) { return (long)((unsigned long)rv_csr_satp() % (1UL << 44)) * 4096 - RAM_BASE; }

/* an empty address space: its root table, 0 if no memory */
long pmap_create(void)
{
    long r = frame_alloc(), l = r ? frame_alloc() : 0;
    if (!l) {
        if (r) frame_unref(r);
        return 0;
    }
    kernel_parts((long *)P2V(r * PAGE), (long *)P2V(l * PAGE));
    return r * PAGE;
}

/* the level-0 table of user page pg, 0 if there is none */
static long *l0_of(long pt, long pg)
{
    long *l1 = table(((long *)P2V(pt))[0]);
    long e = l1[pg / NPTE];
    return valid(e) && !leaf(e) ? table(e) : 0;
}

/* free the tables (uvm_free removed every page already) */
void pmap_destroy(long pt)
{
    if (rv_csr_satp() == satp_of(pt)) arch_pt_load(kpt);   /* not the table in use */
    long l1pte = ((long *)P2V(pt))[0], *l1 = table(l1pte);
    for (long i = 0; i < DEV_L1; i++)
        if (valid(l1[i])) frame_unref(pte_pa(l1[i]) / PAGE);
    frame_unref(pte_pa(l1pte) / PAGE);
    frame_unref(pt / PAGE);
}

/* the frame at user page pg, 0 if none; *prot gets PROT_RW, PROT_R or
 * PROT_NONE */
long pmap_lookup(long pt, long pg, int *prot)
{
    long *l0 = l0_of(pt, pg), e = l0 ? l0[pg % NPTE] : 0;
    if (!valid(e)) e = 0;
    if (prot) *prot = !e ? PROT_NONE : e / PTE_W % 2 ? PROT_RW : PROT_R;
    return e ? pte_pa(e) / PAGE : 0;
}

/* map frame f at user page pg. pmap_enter cannot fail on trivm; here a
 * level-0 table may be needed, and without memory for one the kernel
 * stops */
void pmap_enter(long pt, long pg, long f, int prot)
{
    long *l0 = l0_of(pt, pg);
    if (!l0) {
        long *l1 = table(((long *)P2V(pt))[0]), t = frame_alloc();
        if (!t) panic("pmap: no memory for a page table");
        l1[pg / NPTE] = mkpte(t * PAGE, PTE_V);
        l0 = (long *)P2V(t * PAGE);
    }
    long fl = PTE_V | PTE_R | PTE_X | PTE_U | PTE_A | (prot == PROT_RW ? PTE_W | PTE_D : 0);
    l0[pg % NPTE] = mkpte(f * PAGE, fl);
}

void pmap_remove(long pt, long pg)
{
    long *l0 = l0_of(pt, pg);
    if (l0) l0[pg % NPTE] = 0;
}

/* the first mapped page in [pg, end), else end: empty level-0 tables
 * are skipped whole */
long pmap_next(long pt, long pg, long end)
{
    long *l1 = table(((long *)P2V(pt))[0]);
    while (pg < end) {
        long e = l1[pg / NPTE], next = (pg / NPTE + 1) * NPTE;
        if (valid(e) && !leaf(e)) {
            long *l0 = table(e);
            for (; pg < end && pg < next; pg++) if (valid(l0[pg % NPTE])) return pg;
        }
        pg = next;
    }
    return end;
}

#endif
