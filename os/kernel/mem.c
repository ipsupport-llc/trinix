/* mem.c - physical frames, user address spaces, user memory access.
 *
 * A frame is one page (PAGE trytes). fref[] holds a reference count per
 * frame (text pages are shared between fork()ed processes). The page
 * tables are the machine's (arch/trivm/pmap.c): this file maps, looks
 * up and unmaps pages only through pmap_*.
 */
#include "kernel.h"
#include <limits.h>

#ifndef MAXFRAMES
#define MAXFRAMES 59049             /* 3^10 frames = 3^17 trytes of RAM (machine.h may raise it) */
#endif

long nframes, first_frame;
/* a reference count per frame (machine.h: char is enough only where it
 * is a tryte), in frames of its own taken at boot, as many as the RAM
 * needs: the first run of free frames after the kernel that no reserved
 * range (firmware, FDT, initrd) touches */
static refcnt_t *fref;
static long hint, nfree;               /* frames with no reference */

/* the ranges reserved before fref exists, in frames [lo, hi) */
#define NRESV 256                       /* an FDT may list many reserved ranges */
static long resv_lo[NRESV], resv_hi[NRESV];
static int nresv, booting;

static int resv_frames(long base, long size, long *lo, long *hi)
{
    if (base < 0 || size <= 0 || size > LONG_MAX - base) return 0;
    long a = V2P((char *)base), b = V2P((char *)(base + size));
    if (b <= 0 || a >= nframes * PAGE) return 0;
    if (b > nframes * PAGE) b = nframes * PAGE;
    *lo = a <= 0 ? 0 : a / PAGE;
    *hi = (b + PAGE - 1) / PAGE;
    return 1;
}

void mem_init(long kernel_end)
{
    nframes = bootinfo_memsz() / PAGE;
    if (nframes > MAXFRAMES) nframes = MAXFRAMES;
    first_frame = (kernel_end + PAGE - 1) / PAGE;
    /* collect the reserved ranges first: the table must miss them */
    booting = 1;
    long rb, rs;                         /* the firmware's own RAM (riscv64's SBI part) */
    bootinfo_resv(&rb, &rs);
    mem_reserve(rb, rs);
#ifdef arch_mem_reserve
    arch_mem_reserve();
#endif
    booting = 0;
    long tab = ((long)sizeof(refcnt_t) * nframes + PAGE - 1) / PAGE;
    long at = first_frame;
    for (int moved = 1; moved; ) {
        moved = 0;
        for (int i = 0; i < nresv; i++)
            if (at < resv_hi[i] && resv_lo[i] < at + tab) { at = resv_hi[i]; moved = 1; }
    }
    if (at + tab > nframes) panic("mem: no room for the frame table");
    fref = (refcnt_t *)P2V(at * PAGE);
    for (long f = 0; f < nframes; f++) fref[f] = f < first_frame ? 1 : 0;
    nfree = nframes - first_frame;
    for (long f = at; f < at + tab; f++) if (!fref[f]) { fref[f] = 1; nfree--; }
    for (int i = 0; i < nresv; i++)
        for (long f = resv_lo[i]; f < resv_hi[i]; f++) if (!fref[f]) { fref[f] = 1; nfree--; }
    hint = first_frame;
}

/* Keep a boot-time range of real addresses out of the frame allocator. */
void mem_reserve(long base, long size)
{
    long lo, hi;
    if (!resv_frames(base, size, &lo, &hi)) return;
    if (booting) {
        if (nresv == NRESV) panic("mem: too many reserved ranges");
        resv_lo[nresv] = lo;
        resv_hi[nresv++] = hi;
        return;
    }
    for (long f = lo; f < hi; f++)
        if (!fref[f]) { fref[f] = 1; nfree--; }
}

/* Network input can take or release a run concurrently with VM work.
 * Leaf lock: no allocation, shootdown, balloon I/O or zeroing a newly
 * reserved frame while holding it. Boot reservations precede SMP. */
static long frame_lock;

static void lock_frames(void)
{
    if (ncpu > 1) net_take(&frame_lock, NET_LEAF);
}

static void unlock_frames(void)
{
    if (ncpu > 1) net_drop(&frame_lock);
}

long frames_free(void)
{
    lock_frames();
    long n = nfree;
    unlock_frames();
    return n;
}

/* Boot argument "vmcheck" (trivm -B vmcheck), a debug mode: a free frame
 * holds a poison value in every word, and taking it checks that nobody
 * wrote it after it was freed (a stale mapping or TLB entry would);
 * a page table taken from the pool must be all zero. A violation
 * panics with the frame. Slow: for hunting races, not for use. */
int vm_check;
#define POISON (-1162261467L)          /* -3^19 */

static void poison(long f)
{
    long *w = (long *)P2V(f * PAGE);
    for (int k = 0; k < PAGE / WORD; k++) w[k] = POISON;
}

static void check_poison(long f)
{
    long *w = (long *)P2V(f * PAGE);
    for (int k = 0; k < PAGE / WORD; k++)
        if (w[k] != POISON) {
            kprintf("vmcheck: free frame %ld, word %d = %ld: written after it was freed\n", f, k, w[k]);
            panic("vmcheck");
        }
}

void vm_check_on(void)
{
    vm_check = 1;
    for (long f = first_frame; f < nframes; f++) if (!fref[f]) poison(f);
    kprintf("vmcheck: free frames poisoned\n");
}

/* returns a zeroed frame number, 0 when memory is exhausted */
/* a frame as it is (the caller fills all of it) */
long frame_alloc_raw(void)
{
    BKL_HELD("frame_alloc");
#ifdef arch_frame_pressure
    if (frames_free() < 256) arch_frame_pressure(256);
#endif
    lock_frames();
    for (long i = 0; i < nframes - first_frame; i++) {
        long f = hint + i;
        if (f >= nframes) f = f - nframes + first_frame;
        if (f < first_frame) continue;
        if (!fref[f]) {
            if (vm_check) check_poison(f);
            fref[f] = 1;
            nfree--;
            hint = f + 1;
            unlock_frames();
            return f;
        }
    }
    unlock_frames();
    return 0;
}

/* a frame, zeroed: without the lock when the call site allows it (the
 * frame is ours already, nobody else can reach it) */
long frame_alloc(void)
{
    long f = frame_alloc_raw();
    if (!f) return 0;
    if (UNLOCKING()) kzero_unlocked(P2V(f * PAGE), PAGE);
    else kmemset(P2V(f * PAGE), 0, PAGE);
    return f;
}

void frame_ref(long f)
{
    lock_frames();
    fref[f]++;
    unlock_frames();
}

static void unref(long f, int discarded)
{
    lock_frames();
    if (f < first_frame || f >= nframes || fref[f] <= 0) panic("frame_unref");
    if (--fref[f] == 0) {
        nfree++;
        if (vm_check) poison(f);
#ifdef arch_frame_pressure
        if (reportable) reportable[f] = !discarded;
#endif
    }
    unlock_frames();
}

void frame_unref(long f) { unref(f, 0); }

#ifdef arch_frame_pressure
void frame_discarded(long f) { unref(f, 1); }

/* Reserve a run for host discard without touching its contents.
 * A normal last unref makes a frame eligible, the report's own
 * release clears eligibility again under the same lock. */
static int claim(long first, long count)
{
    if (vm_check || nfree < count + 1024) return 0;
    for (long f = first; f < first + count; f++)
        if (fref[f] || !reportable[f]) return 0;
    for (long f = first; f < first + count; f++) fref[f] = 1;
    nfree -= count;
    return 1;
}

int frames_claim(long first, long count)
{
    lock_frames();
    int ok = claim(first, count);
    unlock_frames();
    return ok;
}
#endif

/* n contiguous zeroed frames: the kernel's address of them, 0 if none
 * (also for n 0 or less) */
char *frames_alloc(int n)
{
    if (n <= 0) return 0;
#ifdef arch_frame_pressure
    /* Only the BKL holder may ask the balloon driver for memory. */
    if ((ncpu == 1 || bkl_owner == arch_hartid() + 1) && frames_free() < n + 256L)
        arch_frame_pressure(n + 256L);
#endif
    lock_frames();
    for (long f = first_frame; f + n <= nframes; f++) {
        int ok = 1;
        for (int k = 0; k < n; k++) if (fref[f + k]) { ok = 0; f += k; break; }
        if (!ok) continue;
        for (int k = 0; k < n; k++) {
            if (vm_check) check_poison(f + k);
            fref[f + k] = 1;
        }
        nfree -= n;
        unlock_frames();
        kmemset(P2V(f * PAGE), 0, (long)n * PAGE);
        return P2V(f * PAGE);
    }
    unlock_frames();
    return 0;
}

/* map fresh zeroed rw pages over [va_lo, va_hi); 0 ok, -1 no memory */
int uvm_map_zero(struct proc *p, long va_lo, long va_hi)
{
    for (long pg = va_lo / PAGE; pg * PAGE < va_hi; pg++) {
        if (pmap_lookup(p->tg->pt, pg, 0)) continue;
        long f = frame_alloc();
        if (!f) return -1;
        pmap_enter(p->tg->pt, pg, f, PROT_RW);
    }
    return 0;
}

/* The mapped pages of p in order, from uvm_next(p, -1) on, -1 after
 * the last. Pages lie below the break (text, data, heap), in the
 * memory mappings (mmap.c, from mmap_lo up) or in the stack; the hole
 * between the break and the lowest of those is not looked at. A
 * process without those set up yet (stack_lo 0) is looked at whole.
 * The machine finds the mapped pages of a range (pmap_next). */
long uvm_next(struct proc *p, long pg)
{
    long pt = p->tg->pt, top = USTACK_TOP / PAGE;
    long lo = (p->tg->brk + PAGE - 1) / PAGE;                      /* the hole */
    long hi = (p->tg->mmap_lo ? p->tg->mmap_lo : p->tg->stack_lo) / PAGE;
    pg++;
    if (lo < hi && pg < lo) {
        pg = pmap_next(pt, pg, lo);
        if (pg < lo) return pg;
    }
    if (lo < hi && pg < hi) pg = hi;
    pg = pmap_next(pt, pg, top);
    return pg < top ? pg : -1;
}

/* pages of p mapped (/proc, procinfo) */
long uvm_pages(struct proc *p)
{
    long n = 0;
    if (p->tg && p->tg->pt) for (long pg = uvm_next(p, -1); pg >= 0; pg = uvm_next(p, pg)) n++;
    return n;
}

void uvm_unmap(struct proc *p, long va_lo, long va_hi)
{
    /* An interrupt can reuse a freed frame even while we own the BKL.
     * Keep the old references until every stale translation is gone. */
    long old[128];
    int n = 0;
    long pt = p->tg->pt, end = (va_hi + PAGE - 1) / PAGE;
    if (end > USTACK_TOP / PAGE) end = USTACK_TOP / PAGE;
    for (long pg = pmap_next(pt, (va_lo + PAGE - 1) / PAGE, end); pg < end; pg = pmap_next(pt, pg + 1, end)) {
        old[n++] = pmap_lookup(pt, pg, 0);
        pmap_remove(pt, pg);
        if (n == 128) {
            tlb_shootdown(p->tg);
            while (n) frame_unref(old[--n]);
        }
    }
    if (n) tlb_shootdown(p->tg);
    while (n) frame_unref(old[--n]);
}

void uvm_free(struct proc *p)
{
    if (!p->tg->pt) return;
    /* never free the table this hart runs on: the last thread of a
     * process (thread_leave) and exec did, and went on on it until the
     * next switch. Once its frame came back from frames_alloc (a TCP
     * buffer, zeroed, for a packet the scheduler's interrupt poll took
     * in), the kernel's own mappings were gone from under the hart: its
     * next TLB miss faulted, and the fault handler too, with interrupts
     * off and the big lock held. The VisionFive 2 stopped so whenever a
     * threaded iperf3 ended with traffic still coming. */
    if (arch_pt_current() == p->tg->pt) arch_pt_idle();
    for (long pg = uvm_next(p, -1); pg >= 0; pg = uvm_next(p, pg)) {
        frame_unref(pmap_lookup(p->tg->pt, pg, 0));
        pmap_remove(p->tg->pt, pg);                /* the table goes back clean */
    }
    pmap_destroy(p->tg->pt);
    p->tg->pt = 0;
}

/* Copy-on-write. fork shares every page: read-only (text) pages as
 * they are, writable ones made read-only in both address spaces. A write
 * to such a page faults (cow_fault): the writer gets a copy of its own,
 * or the page back writable when nobody else holds it any more. A
 * read-only page is one of these when it lies outside the program's text
 * and outside the memory mappings (whose pages are mm_fork's). Under the
 * big lock: the frames' counts are shared with other processes. */
static int cow_page(struct tgroup *g, long pg)
{
    long va = pg * PAGE;
    if (va >= g->text_lo && va < g->text_hi) return 0;
    return !(g->nvma && mm_in(g, va));
}

/* the TLBs that may hold p's old entry for a page */
static void cow_flush(struct proc *p)
{
    if (p->tg->nthreads > 1) tlb_shootdown(p->tg);
    else if (arch_pt_current() == p->tg->pt) arch_pt_load(p->tg->pt);
}

int cow_fault(struct proc *p, long va)
{
    if (va < 0 || va >= USTACK_TOP) return -1;
    int prot;
    long pg = va / PAGE, f = pmap_lookup(p->tg->pt, pg, &prot);
    if (!f || !cow_page(p->tg, pg)) return -1;
    if (prot == PROT_RW) return 0;                 /* another thread got here first */
    lock_frames();
    int shared = fref[f] > 1;
    unlock_frames();
    if (shared) {
        long n = frame_alloc_raw();
        if (!n) return -1;
        kmemcpy(P2V(n * PAGE), P2V(f * PAGE), PAGE);
        pmap_enter(p->tg->pt, pg, n, PROT_RW);
        frame_unref(f);
        /* futexes are keyed by physical address (thread.c): this
         * process's threads asleep on a word of the page follow it */
        for (int i = 0; i < nprocs; i++) {
            struct proc *q = &PROC_AT(i);
            if (q->tg == p->tg && q->state == P_SLEEPING && q->chan >= f * PAGE && q->chan < (f + 1) * PAGE)
                q->chan += (n - f) * PAGE;
        }
    } else pmap_enter(p->tg->pt, pg, f, PROT_RW);  /* the last holder: no copy */
    cow_flush(p);
    return 0;
}

/* duplicate an address space, sharing its pages (above). The pages of
 * memory mappings are mm_fork's: the child maps them again from its own
 * mappings when it touches them. */
int uvm_copy(struct proc *dst, struct proc *src)
{
    int shared = 0;
    /* Another thread may be copying into a pinned page without the big
     * lock (netio.c): shared, the copy's tail would land in the frame
     * the child keeps once the parent breaks the sharing, and the
     * parent would lose it. While anything is pinned, writable pages
     * are copied now, as before copy-on-write (rare: a fork during a
     * socket transfer of another thread). */
    int eager = src->tg->pinned > 0;
    dst->tg->text_lo = src->tg->text_lo;
    dst->tg->text_hi = src->tg->text_hi;
    for (long pg = uvm_next(src, -1); pg >= 0; pg = uvm_next(src, pg)) {
        int prot;
        if (src->tg->nvma && mm_in(src->tg, pg * PAGE)) continue;
        long sf = pmap_lookup(src->tg->pt, pg, &prot);
        if (eager && prot == PROT_RW) {
            long nf = frame_alloc_raw();
            if (!nf) {
                if (shared) cow_flush(src);   /* pages already made read-only: no stale writable entries */
                return -ENOMEM;
            }
            kmemcpy(P2V(nf * PAGE), P2V(sf * PAGE), PAGE);
            pmap_enter(dst->tg->pt, pg, nf, PROT_RW);
            continue;
        }
        frame_ref(sf);
        pmap_enter(dst->tg->pt, pg, sf, PROT_R);
        if (prot == PROT_RW) {
            pmap_enter(src->tg->pt, pg, sf, PROT_R);
            shared = 1;
        }
    }
    if (shared) cow_flush(src);
    return 0;
}

/* grow the stack down to cover va; 0 ok */
static int grow_stack(struct proc *p, long va)
{
    if (va >= p->tg->stack_lo || va < USTACK_TOP - USTACK_MAX || va < p->tg->brk + PAGE) return -1;
    long lo = va / PAGE * PAGE;
    if (uvm_map_zero(p, lo, p->tg->stack_lo) < 0) return -1;
    p->tg->stack_lo = lo;
    return 0;
}

int stack_fault(struct proc *p, long va) { return grow_stack(p, va); }

long va2pa(struct proc *p, long va, int write)
{
    if (va < 0 || va >= USTACK_TOP) return -1;
    int prot;
    long f = pmap_lookup(p->tg->pt, va / PAGE, &prot);
    if (!f) {                          /* a mapping's page not touched yet, or the stack's */
        if (mm_fault(p, va, write) < 0 && grow_stack(p, va) < 0) return -1;
        f = pmap_lookup(p->tg->pt, va / PAGE, &prot);
    }
    if (prot != PROT_RW && write) {                /* a page fork shared: the kernel writes a copy */
        if (cow_fault(p, va) < 0) return -1;
        f = pmap_lookup(p->tg->pt, va / PAGE, &prot);
    }
    return f * PAGE + va % PAGE;
}

int copyout(struct proc *p, long va, char *src, long n)
{
    while (n > 0) {
        long pa = va2pa(p, va, 1);
        if (pa < 0) return -1;
        long k = PAGE - va % PAGE;
        if (k > n) k = n;
        kmemcpy(P2V(pa), src, k);
        va += k;
        src += k;
        n -= k;
    }
    return 0;
}

/* n zero units into p's memory at va, a page at a time (read of
 * /dev/zero): no buffer to fill and copy */
int zeroout(struct proc *p, long va, long n)
{
    while (n > 0) {
        long pa = va2pa(p, va, 1);
        if (pa < 0) return -1;
        long k = PAGE - va % PAGE;
        if (k > n) k = n;
        kmemset(P2V(pa), 0, k);
        va += k;
        n -= k;
    }
    return 0;
}

int copyin(struct proc *p, char *dst, long va, long n)
{
    while (n > 0) {
        long pa = va2pa(p, va, 0);
        if (pa < 0) return -1;
        long k = PAGE - va % PAGE;
        if (k > n) k = n;
        kmemcpy(dst, P2V(pa), k);
        va += k;
        dst += k;
        n -= k;
    }
    return 0;
}

/* copy a NUL-terminated string; -1 fault, -2 too long */
int copyinstr(struct proc *p, char *dst, long va, long max)
{
    for (long i = 0; i < max; i++) {
        long pa = va2pa(p, va + i, 0);
        if (pa < 0) return -1;
        dst[i] = *P2V(pa);
        if (!dst[i]) return 0;
    }
    return -2;
}

int fetchword(struct proc *p, long va, long *v)
{
    if (va % WORD) return -1;
    long pa = va2pa(p, va, 0);
    if (pa < 0) return -1;
    *v = *(long *)P2V(pa);
    return 0;
}

/* the bit-operator helpers (os/lib/arch/trivm/rt.c) ask for a table when they get
 * busy; the kernel gives none, and they keep the small one */
void *__rt_alloc(long n)
{
    (void)n;
    return 0;
}
