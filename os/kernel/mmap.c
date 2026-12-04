/* mmap.c - memory mappings: mmap, munmap, mprotect (docs/OS.md
 * "Memory mappings").
 *
 * A mapping (struct vma) is a page-aligned range in the hole between
 * the heap and the stack, placed from MM_TOP down; struct tgroup keeps
 * them sorted by address in a frame (vma, nvma) and the lowest start
 * (mmap_lo), which bounds the heap and tells uvm_next where the hole
 * ends. Each mapping has an array with a frame per page, 0 for a page
 * not touched yet: the array is what the mapping holds (a reference per
 * frame), the page table only a cache of it (a reference per PTE). A
 * page is mapped when it is first touched (mm_fault, from a page fault
 * or from va2pa), with the mapping's protection; PROT_NONE takes the
 * PTEs away and keeps the frames. fork shares a MAP_SHARED mapping's
 * frames and copies a private one's (mm_fork); the threads of a process
 * share all of it.
 *
 * A file mapped MAP_PRIVATE is read into its frames when it is mapped.
 * A file mapped MAP_SHARED has one object (struct shobj) for all its
 * mappers, in every process: its frames hold the file from page 0, and
 * when the last mapping of it goes, a writable one is written back to
 * the file (up to the file's size then). Not coherent with read() and
 * write() meanwhile.
 */
#include "kernel.h"

#ifndef ENODEV
#define ENODEV 19
#endif

#define MM_READ     1                   /* PROT_* of <sys/mman.h> */
#define MM_WRITE    2
#define MM_EXEC     4
#define MAP_SHARED  1
#define MAP_PRIVATE 2
#define MAP_FIXED   16
#define MAP_ANON    32
#define MM_TOP (USTACK_TOP - USTACK_MAX - PAGE)   /* mappings end below the stack's limit and a guard page */
#define NVMA 64                         /* mappings per process: fits a frame on both machines */
#define NSHOBJ 32                       /* files mapped MAP_SHARED at once, system wide */

struct shobj {
    struct inode *ip;                   /* held; 0: a free slot */
    long n;                             /* pages, from the file's first */
    long *fr, frn;                      /* a frame per page; the frames the array takes */
    int refs, wr;                       /* mappings of it; one was writable: write back */
};
static struct shobj shobjs[NSHOBJ];

struct vma {
    long lo, hi;                        /* [lo, hi) */
    int prot;                           /* MM_* */
    int shared;                         /* MAP_SHARED */
    int maywrite;                       /* PROT_WRITE may be set (the file was opened for it) */
    long *fr, frn;                      /* a frame per page, 0 not touched yet */
    struct shobj *obj;                  /* a shared file's object */
};

/* an array of n frame numbers in frames of its own; 0 if no memory.
 * n is checked first, so the count of frames cannot overflow on its way
 * to frames_alloc: an array larger than all memory is never there */
static long *arr_alloc(long n, long *frn)
{
    if (n <= 0 || n / (PAGE / (long)sizeof(long)) >= nframes) return 0;
    *frn = (n * (long)sizeof(long) + PAGE - 1) / PAGE;
    return (long *)frames_alloc((int)*frn);
}

static long npages(struct vma *v) { return (v->hi - v->lo) / PAGE; }
static int pmprot(int prot) { return prot & MM_WRITE ? PROT_RW : PROT_R; }

static struct vma *vfind(struct tgroup *g, long va)
{
    for (int i = 0; i < g->nvma; i++)
        if (va >= g->vma[i].lo && va < g->vma[i].hi) return &g->vma[i];
    return 0;
}

int mm_in(struct tgroup *g, long va) { return vfind(g, va) != 0; }

static void set_lo(struct tgroup *g) { g->mmap_lo = g->nvma ? g->vma[0].lo : 0; }

/* ---- shared file objects ---- */

static void shobj_sync(struct shobj *o)
{
    struct inode *ip = o->ip;
    for (long k = 0; k < o->n && k * PAGE < ip->size; k++) {
        long m = ip->size - k * PAGE;
        writei(ip, 0, (long)P2V(o->fr[k] * PAGE), k * PAGE, m > PAGE ? PAGE : m);
    }
}

static void shobj_put(struct shobj *o)
{
    if (--o->refs > 0) return;
    if (o->wr) shobj_sync(o);
    for (long k = 0; k < o->n; k++) frame_unref(o->fr[k]);
    if (o->fr) frames_release(o->fr, o->frn);
    iput(o->ip);
    kmemset((char *)o, 0, sizeof *o);
}

/* ip's object with at least n pages, a reference taken; 0 if no memory */
static struct shobj *shobj_get(struct inode *ip, long n, int wr)
{
    struct shobj *o = 0;
    for (int i = 0; i < NSHOBJ && !o; i++) if (shobjs[i].ip == ip) o = &shobjs[i];
    for (int i = 0; i < NSHOBJ && !o; i++)
        if (!shobjs[i].ip) {
            o = &shobjs[i];
            kmemset((char *)o, 0, sizeof *o);
            o->ip = idup(ip);
        }
    if (!o) return 0;
    if (o->n < n) {                     /* grow: the frames there stay, more are read */
        long frn, *a = arr_alloc(n, &frn), k;
        if (a) {
            for (k = 0; k < o->n; k++) a[k] = o->fr[k];
            for (; k < n; k++) {
                long f = frame_alloc();
                if (!f) break;
                a[k] = f;
                if (k * PAGE < ip->size) readi(ip, 0, (long)P2V(f * PAGE), k * PAGE, PAGE);
            }
            if (k < n) {
                for (long j = o->n; j < k; j++) frame_unref(a[j]);
                frames_release(a, frn);
                a = 0;
            }
        }
        if (!a) {
            if (!o->refs) { iput(o->ip); o->ip = 0; }
            return 0;
        }
        if (o->fr) frames_release(o->fr, o->frn);
        o->fr = a;
        o->frn = frn;
        o->n = n;
    }
    if (wr) o->wr = 1;
    o->refs++;
    return o;
}

/* ---- mappings ---- */

/* what a mapping holds: its frames and its object (not its PTEs) */
static void vrelease(struct vma *v)
{
    for (long k = 0; k < npages(v); k++) if (v->fr[k]) frame_unref(v->fr[k]);
    frames_release(v->fr, v->frn);
    if (v->obj) shobj_put(v->obj);
}

/* split mapping i at address at (inside it): [lo, at) stays i, [at, hi) becomes i + 1 */
static int vsplit(struct tgroup *g, int i, long at)
{
    if (g->nvma >= NVMA) return -ENOMEM;
    struct vma *v = &g->vma[i];
    long k0 = (at - v->lo) / PAGE, n = (v->hi - at) / PAGE, frn;
    long *a = arr_alloc(n, &frn);
    if (!a) return -ENOMEM;
    for (int j = g->nvma; j > i + 1; j--) g->vma[j] = g->vma[j - 1];
    g->nvma++;
    struct vma *t = &g->vma[i + 1];
    *t = *v;
    t->lo = at;
    t->fr = a;
    t->frn = frn;
    for (long k = 0; k < n; k++) {
        a[k] = v->fr[k0 + k];
        v->fr[k0 + k] = 0;
    }
    if (t->obj) t->obj->refs++;
    v->hi = at;
    return 0;
}

/* make at a boundary between mappings */
static int vcut(struct tgroup *g, long at)
{
    for (int i = 0; i < g->nvma; i++)
        if (g->vma[i].lo < at && at < g->vma[i].hi) return vsplit(g, i, at);
    return 0;
}

/* remove every mapping in [lo, hi) */
static int unmap_range(struct proc *p, long lo, long hi)
{
    struct tgroup *g = p->tg;
    int any = 0;
    if (vcut(g, lo) < 0 || vcut(g, hi) < 0) return -ENOMEM;
    for (int i = g->nvma - 1; i >= 0; i--) {
        struct vma *v = &g->vma[i];
        if (v->lo < lo || v->hi > hi) continue;
        uvm_unmap(p, v->lo, v->hi);
        vrelease(v);
        for (int j = i; j + 1 < g->nvma; j++) g->vma[j] = g->vma[j + 1];
        g->nvma--;
        any = 1;
    }
    set_lo(g);
    if (any) tlb_shootdown(g);         /* other threads' harts may hold the old pages */
    return 0;
}

/* the page at va of a mapping, on its first touch (or after
 * PROT_NONE): 0 when it is mapped now, -1 when va is in no mapping or
 * the mapping does not allow the access */
int mm_fault(struct proc *p, long va, int write)
{
    struct tgroup *g = p->tg;
    struct vma *v = g->nvma ? vfind(g, va) : 0;
    if (!v || !v->prot || (write && !(v->prot & MM_WRITE))) return -1;
    long pg = va / PAGE, k = pg - v->lo / PAGE;
    if (!v->fr[k]) {
        long f = frame_alloc();
        if (!f) return -1;
        v->fr[k] = f;
    }
    if (!pmap_lookup(g->pt, pg, 0)) {
        frame_ref(v->fr[k]);
        pmap_enter(g->pt, pg, v->fr[k], pmprot(v->prot));
    }
    return 0;
}

/* the lowest address of the gap: a page above the break (MAP_FIXED's
 * floor; sbrk keeps the break a page below every mapping) */
static long gap_floor(struct tgroup *g) { return (g->brk + PAGE - 1) / PAGE * PAGE + PAGE; }

/* the highest free range of size below MM_TOP and above floor, -1 if none */
static long vplace(struct tgroup *g, long size, long floor)
{
    long hi = MM_TOP;
    for (int i = g->nvma - 1; i >= -1; i--) {
        long below = i >= 0 && g->vma[i].hi > floor ? g->vma[i].hi : floor;
        if (hi - size >= below) return hi - size;
        if (i >= 0) hi = g->vma[i].lo;
    }
    return -1;
}

/* mmap(&args): args = addr, len, prot, flags, fd, off -> the address */
static long sys_mmap6(long va)
{
    long a[6];
    struct tgroup *g = cur->tg;
    if (copyin(cur, (char *)a, va, sizeof a) < 0) return -EFAULT;
    long addr = a[0], len = a[1], prot = a[2], flags = a[3], fd = a[4], off = a[5];
    int shared = flags & MAP_SHARED ? 1 : 0, maywrite = 1;
    if (len <= 0 || shared == (flags & MAP_PRIVATE ? 1 : 0) || prot < 0 || prot > 7) return -EINVAL;
    if (len > MM_TOP) return -ENOMEM;  /* no larger hole; and n * PAGE below cannot overflow */
    long n = (len + PAGE - 1) / PAGE;
    struct inode *ip = 0;
    if (!(flags & MAP_ANON)) {
        struct file *f = fd_get(g, fd);
        if (!f) return -EBADF;
        if (f->type != FD_INODE) return -ENODEV;
        if (off < 0 || off % PAGE) return -EINVAL;
        if (f->ip->type == T_DEV && f->ip->major == DEV_ZERO) ip = 0;   /* /dev/zero: anonymous */
        else if (f->ip->type != T_FILE || f->ip->inum >= PROC_INO) return -ENODEV;
        else {
            if (!f->readable) return -EACCES;
            ip = f->ip;
            if (shared) maywrite = f->writable;
            if ((prot & MM_WRITE) && !maywrite) return -EACCES;
        }
    }
    long lo, floor = gap_floor(g);
    if (flags & MAP_FIXED) {
        if (addr % PAGE || addr < floor || n > (MM_TOP - addr) / PAGE) return -EINVAL;
        lo = addr;
    } else if ((lo = vplace(g, n * PAGE, floor)) < 0) return -ENOMEM;
    if (!g->vma && !(g->vma = (struct vma *)frames_alloc(1))) return -ENOMEM;
    if (flags & MAP_FIXED) {
        int r = unmap_range(cur, lo, lo + n * PAGE);
        if (r < 0) return r;
    }
    if (g->nvma >= NVMA) return -ENOMEM;
    struct vma v;
    kmemset((char *)&v, 0, sizeof v);
    v.lo = lo;
    v.hi = lo + n * PAGE;
    v.prot = (int)prot;
    v.shared = shared;
    v.maywrite = maywrite;
    if (!(v.fr = arr_alloc(n, &v.frn))) return -ENOMEM;
    if (ip && shared) {                 /* the object's frames */
        long o0 = off / PAGE;           /* the object holds pages 0 to o0 + n: never more than there are frames */
        if (o0 > nframes || o0 + n > nframes || !(v.obj = shobj_get(ip, o0 + n, (prot & MM_WRITE) != 0))) {
            frames_release(v.fr, v.frn);
            return -ENOMEM;
        }
        for (long k = 0; k < n; k++) {
            v.fr[k] = v.obj->fr[o0 + k];
            frame_ref(v.fr[k]);
        }
    } else if (ip) {                    /* a private copy of the file's pages; past its end: zero */
        for (long k = 0; k < n && off < ip->size && k * PAGE < ip->size - off; k++) {
            long f = frame_alloc();
            if (!f) {
                vrelease(&v);
                return -ENOMEM;
            }
            v.fr[k] = f;
            readi(ip, 0, (long)P2V(f * PAGE), off + k * PAGE, PAGE);
        }
    }
    int i = g->nvma;
    for (; i > 0 && g->vma[i - 1].lo > lo; i--) g->vma[i] = g->vma[i - 1];
    g->vma[i] = v;
    g->nvma++;
    set_lo(g);
    return lo;
}

static long sys_munmap(long addr, long len)
{
    if (addr % PAGE || addr < gap_floor(cur->tg) || len <= 0 || len > MM_TOP || addr > MM_TOP) return -EINVAL;
    return unmap_range(cur, addr, addr + (len + PAGE - 1) / PAGE * PAGE);
}

/* every page of [addr, addr + len) must be mapped; PROT_WRITE needs a
 * mapping that may be written (a shared file opened for writing) */
static long sys_mprotect(long addr, long len, long prot)
{
    struct tgroup *g = cur->tg;
    if (addr % PAGE || addr < gap_floor(g) || len <= 0 || len > MM_TOP || addr > MM_TOP || prot < 0 || prot > 7)
        return -EINVAL;
    long end = addr + (len + PAGE - 1) / PAGE * PAGE;
    for (long a = addr; a < end;) {
        struct vma *v = vfind(g, a);
        if (!v) return -ENOMEM;
        if ((prot & MM_WRITE) && !v->maywrite) return -EACCES;
        a = v->hi;
    }
    if (vcut(g, addr) < 0 || vcut(g, end) < 0) return -ENOMEM;
    long pt = g->pt;
    for (int i = 0; i < g->nvma; i++) {
        struct vma *v = &g->vma[i];
        if (v->lo < addr || v->hi > end) continue;
        v->prot = (int)prot;
        if (v->obj && (prot & MM_WRITE)) v->obj->wr = 1;   /* it may be written now: write it back */
        long e = v->hi / PAGE;
        for (long pg = pmap_next(pt, v->lo / PAGE, e); pg < e; pg = pmap_next(pt, pg + 1, e)) {
            long f = pmap_lookup(pt, pg, 0);
            if (prot) pmap_enter(pt, pg, f, pmprot((int)prot));
            else {                      /* the frame stays in the mapping */
                frame_unref(f);
                pmap_remove(pt, pg);
            }
        }
    }
    tlb_shootdown(g);
    return 0;
}

/* fork: the child's mappings, from the parent's. A shared one's
 * untouched pages get frames first, so both see the same ones. On
 * failure the caller frees what was made (mm_free). */
int mm_fork(struct proc *child, struct proc *parent)
{
    struct tgroup *g = child->tg, *pg = parent->tg;
    if (!pg->nvma) return 0;
    if (!(g->vma = (struct vma *)frames_alloc(1))) return -1;
    for (int i = 0; i < pg->nvma; i++) {
        struct vma *s = &pg->vma[i], *d = &g->vma[i];
        long n = npages(s);
        *d = *s;
        if (!(d->fr = arr_alloc(n, &d->frn))) return -1;
        if (d->obj) d->obj->refs++;
        g->nvma = i + 1;
        set_lo(g);
        for (long k = 0; k < n; k++) {
            long f = s->fr[k];
            if (s->shared) {
                if (!f && !(f = s->fr[k] = frame_alloc())) return -1;
                frame_ref(f);
                d->fr[k] = f;
            } else if (f) {
                long nf = frame_alloc_raw();          /* all of it is copied over */
                if (!nf) return -1;
                if (UNLOCKING()) kcopy_unlocked(P2V(nf * PAGE), P2V(f * PAGE), PAGE);
                else kmemcpy(P2V(nf * PAGE), P2V(f * PAGE), PAGE);
                d->fr[k] = nf;
            }
        }
    }
    return 0;
}

/* exec and exit: the mappings go (after uvm_free took their PTEs) */
void mm_free(struct tgroup *g)
{
    if (!g->vma) return;
    for (int i = 0; i < g->nvma; i++) vrelease(&g->vma[i]);
    frames_release(g->vma, 1);
    g->vma = 0;
    g->nvma = 0;
    g->mmap_lo = 0;
}

long sys_mmap(long num, long a1, long a2, long a3)
{
    switch (num) {
    case 90: return sys_mmap6(a1);
    case 91: return sys_munmap(a1, a2);
    case 92: return sys_mprotect(a1, a2, a3);
    }
    return -ENOSYS;
}
