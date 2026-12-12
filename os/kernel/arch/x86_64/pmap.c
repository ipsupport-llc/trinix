/* pmap.c - 4-level page tables for x86-64 (riscv64's is
 * arch/riscv64/pmap.c; docs/PORT-X86-64.md §3).
 *
 * Every address space is a PML4 (its physical address is struct
 * tgroup's pt) whose entry 0 covers the low 512 GiB through one
 * PDPT:
 *   - PDPT[0] and [1]: the user space [0, USTACK_TOP), 2 GiB, through
 *     per-space PD and PT tables made as pmap_enter needs them;
 *   - PDPT[4]: the top physical gigabyte (the LAPIC) at 4 GiB;
 *   - PDPT[2] and [3]: all of RAM at RAM_BASE + pa (2 MiB pages,
 *     supervisor), two PD tables every space shares (entry.tas's
 *     x_kpd0 and x_kpd1), so the kernel's pointers are RAM_BASE
 *     plus physical addresses (machine.h P2V);
 *   - nothing else.
 * The kernel's own table (x_kpml4, x_kpdpt in entry.tas) has the same
 * kernel parts and no user pages; it is the one in CR3 at boot and
 * whenever the current table is being freed.
 *
 * A user page is readable and executable when present (the NX bit
 * stays off, as R and X are one on riscv64's map too); PROT_RW adds
 * the writable and dirty bits. */
#include "../../kernel.h"

#ifdef __x86_64__

#define PTE_P 1L
#define PTE_W 2L
#define PTE_U 4L
#define PTE_A 32L
#define PTE_D 64L
#define PTE_PS 128L
#define NPTE  512
#define ADDR_MASK 0x7FFFFFFFF000L   /* bits 12..50: the next table or the frame */

extern long x_kpml4[NPTE], x_kpdpt[NPTE], x_kpd0[NPTE], x_kpd1[NPTE], x_kpd_mmio[NPTE];
static long kpt;                                /* the kernel's table */

/* a PTE pointing at physical address pa, and back */
static long mkpte(long pa, long flags) { return (pa & ADDR_MASK) + flags; }
static long pte_pa(long pte) { return pte & ADDR_MASK; }
static long *table(long pte) { return (long *)P2V(pte_pa(pte)); }
static int valid(long pte) { return pte % 2 != 0; }

static void kernel_parts(long *pml4, long *pdpt)
{
    pdpt[2] = mkpte(V2P(x_kpd0), PTE_P | PTE_W);
    pdpt[3] = mkpte(V2P(x_kpd1), PTE_P | PTE_W);
    pdpt[4] = mkpte(V2P(x_kpd_mmio), PTE_P | PTE_W);   /* the MMIO window (the LAPIC), VA 4 GiB */
    pml4[0] = mkpte(V2P(pdpt), PTE_P | PTE_W | PTE_U);
}

/* entry.tas, before kmain: RAM's 2 MiB pages, the kernel's table,
 * then onto it */
void x_vm_init(void)
{
    for (long i = 0; i < NPTE; i++) {
        x_kpd0[i] = i * 2L * 1024 * 1024 + (PTE_P | PTE_W | PTE_PS);
        x_kpd1[i] = 512L * 2 * 1024 * 1024 + i * 2L * 1024 * 1024 + (PTE_P | PTE_W | PTE_PS);
        x_kpd_mmio[i] = 0xC0000000L + i * 2L * 1024 * 1024 + (PTE_P | PTE_W | PTE_PS | 16);
    }
    kernel_parts(x_kpml4, x_kpdpt);
    kpt = V2P(x_kpml4);
    arch_pt_load(kpt);
}

void arch_pt_load(long pt) { x_set_cr3(pt); }

long x_kernel_pt(void) { return kpt; }

/* an idle CPU: the kernel's table, as at boot */
void x_vm_ap(void) { arch_pt_load(kpt); }

long arch_pt_current(void) { return x_get_cr3() & ADDR_MASK; }

/* an empty address space: its PML4's physical address, 0 if none */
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

/* the PT (or PD, for level 1) of user page pg, 0 if there is none;
 * level 2 is the PD, level 1 the PT */
static long *tab_of(long pt, long pg, int level)
{
    long *pdpt = table(((long *)P2V(pt))[0]);
    long e = pdpt[pg / (NPTE * NPTE)];
    if (!valid(e)) return 0;
    if (level == 2) return table(e);
    e = table(e)[pg / NPTE % NPTE];
    return valid(e) ? table(e) : 0;
}

/* free the tables (uvm_free removed every page already) */
void pmap_destroy(long pt)
{
    if (x_get_cr3() == pt) arch_pt_load(kpt);   /* not the table in use */
    long pdptpte = ((long *)P2V(pt))[0], *pdpt = table(pdptpte);
    for (long i = 0; i < 2; i++) {
        if (!valid(pdpt[i])) continue;
        long *pd = table(pdpt[i]);
        for (long j = 0; j < NPTE; j++)
            if (valid(pd[j])) frame_unref(pte_pa(pd[j]) / PAGE);
        frame_unref(pte_pa(pdpt[i]) / PAGE);
    }
    frame_unref(pte_pa(pdptpte) / PAGE);
    frame_unref(pt / PAGE);
}

/* the frame at user page pg, 0 if none; *prot gets PROT_RW, PROT_R or
 * PROT_NONE */
long pmap_lookup(long pt, long pg, int *prot)
{
    long *l = tab_of(pt, pg, 1), e = l ? l[pg % NPTE] : 0;
    if (!valid(e)) e = 0;
    if (prot) *prot = !e ? PROT_NONE : e / PTE_W % 2 ? PROT_RW : PROT_R;
    return e ? pte_pa(e) / PAGE : 0;
}

/* map frame f at user page pg; a PD or PT table may be needed, and
 * without memory for one the kernel stops (as on riscv64) */
void pmap_enter(long pt, long pg, long f, int prot)
{
    long *pd = tab_of(pt, pg, 2);
    if (!pd) {
        long *pdpt = table(((long *)P2V(pt))[0]), t = frame_alloc();
        if (!t) panic("pmap: no memory for a page table");
        pdpt[pg / (NPTE * NPTE)] = mkpte(t * PAGE, PTE_P | PTE_W | PTE_U);
        pd = (long *)P2V(t * PAGE);
    }
    long *l = tab_of(pt, pg, 1);
    if (!l) {
        long t = frame_alloc();
        if (!t) panic("pmap: no memory for a page table");
        pd[pg / NPTE % NPTE] = mkpte(t * PAGE, PTE_P | PTE_W | PTE_U);
        l = (long *)P2V(t * PAGE);
    }
    long fl = PTE_P | PTE_U | PTE_A | (prot == PROT_RW ? PTE_W | PTE_D : 0);
    l[pg % NPTE] = mkpte(f * PAGE, fl);
}

void pmap_remove(long pt, long pg)
{
    long *l = tab_of(pt, pg, 1);
    if (l) l[pg % NPTE] = 0;
}

/* the first mapped page in [pg, end), else end: empty PD and PT
 * tables are skipped whole */
long pmap_next(long pt, long pg, long end)
{
    long *pdpt = table(((long *)P2V(pt))[0]);
    while (pg < end) {
        long e = pdpt[pg / (NPTE * NPTE)], next = (pg / NPTE + 1) * NPTE;
        if (!valid(e)) { pg = (pg / (NPTE * NPTE) + 1) * NPTE * NPTE; continue; }
        if (valid(e)) {
            long pe = table(e)[pg / NPTE % NPTE];
            if (valid(pe)) {
                long *l = table(pe);
                for (; pg < end && pg < next; pg++) if (valid(l[pg % NPTE])) return pg;
            }
        }
        pg = next;
    }
    return end;
}

#endif
