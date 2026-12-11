/* tygc.c - Tryton's garbage collector (docs/TRYTON.md, "Memory").
 *
 * Mark and sweep over malloc, not moving. Every block of the runtime
 * comes from ty_gcalloc (words that may hold pointers: scanned, zeroed)
 * or ty_gcleaf (text and bytes: never scanned). A block has a header of
 * two words, its size in trytes and its state (kind, mark), and an
 * entry in a table of all blocks that a collection sorts by address.
 *
 * The roots are found conservatively: the C stack from the collector's
 * frame up to argv (the callee-saved registers are put on it by
 * setjmp), and the program's data and bss (_data.._end). Any word
 * there, and any word of a scanned block, that points into a block
 * (anywhere from its header to one past its end) keeps it. Memory that
 * the runtime did not get from here (libc's, libtnn's models, the TLS
 * library's state) is neither scanned nor freed: the runtime never
 * keeps the only pointer to a block there.
 *
 * A collection runs before an allocation once the blocks allocated
 * since the last one add up to the live size after it (at least
 * GCMIN trytes), when malloc fails, and at gc.collect(). Tryton
 * programs are single-threaded; so is this.
 *
 * TY_GCSTRESS=1 in the environment collects before every allocation
 * and fills freed blocks with -9841 trytes, so that a block freed while
 * still in use shows at once. TY_GCSTATS=1 prints the counts on stderr
 * at exit, TY_GCSTATS=2 also after every collection. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <unistd.h>
#include <tryton.h>

#define HW 2                       /* header words: size in trytes, state */
#define W ((long)sizeof(long))     /* 3 on trivm */
#define MARK 1000                  /* state = kind (+ MARK while marked) */
#define GCMIN 531441L              /* 3^12 trytes between collections at least */
#define NFIN 8

static long **blk;                 /* every block (its payload), sorted below nsorted */
static long **spare;               /* as large as blk: sorting goes through it */
static long nblk, capblk, nsorted;
static long **mstack;              /* blocks marked but not scanned yet */
static long nmark, capmark;
static long below, above;          /* no block lies at or outside these (kept off by one: they are in bss) */
static long *stacktop;
static long since, trigger = GCMIN, live, inuse, peak, total, ncoll, nfreed;
static int stress, stats, busy;
static char *brk0;
static void (*fins[NFIN])(void *);  /* kinds 2..: scanned, with a finalizer */
static long nfins = 2;

extern long _data[], _end[];       /* tld gives both machines these */

static void stats_out(void)
{
    char buf[200];
    long heap = brk0 ? (long)((char *)sbrk(0) - brk0) : 0;
    snprintf(buf, sizeof buf, "gc: %ld collections, %ld trytes allocated, %ld freed blocks, peak %ld trytes, live %ld, heap %ld\n",
             ncoll, total, nfreed, peak, live, heap);
    write(2, buf, strlen(buf));
}

static void stats_exit(void)
{
    if (stats > 1) write(2, "at exit: ", 9);
    stats_out();
}

/* from ty_init: the top of the stack (argv lies above main's frame) */
void ty_gcinit(char **argv)
{
    char *s = getenv("TY_GCSTRESS");
    stress = s && *s && *s != '0';
    s = getenv("TY_GCSTATS");
    stats = s && *s && *s != '0' ? (*s == '2' ? 2 : 1) : 0;
    brk0 = sbrk(0);
    if (stats) atexit(stats_exit);
    stacktop = (long *)argv;
}

static void *grow(void *old, long n, long *cap, long size)
{
    long c = *cap ? *cap * 2 : 1024;
    while (c < n) c *= 2;
    void *p = malloc(c * size);
    if (!p) ty_fatal("MemoryError", "out of memory (the collector's tables)");
    if (old) { memcpy(p, old, *cap * size); free(old); }
    *cap = c;
    return p;
}

static void *gcnew(long n, long kind)
{
    long *h;
    if (n < 1) n = 1;
    if (stress || since >= trigger) ty_gccollect();
    h = malloc(HW * W + n);
    if (!h) {
        ty_gccollect();
        h = malloc(HW * W + n);
        if (!h) ty_fatal("MemoryError", "out of memory");
    }
    h[0] = n;
    h[1] = kind;
    if (nblk == capblk) {          /* the tables only grow: no malloc churn per collection */
        long c = capblk;
        free(spare);
        blk = grow(blk, nblk + 1, &capblk, sizeof *blk);
        spare = grow(0, capblk, &c, sizeof *blk);
    }
    blk[nblk++] = h + HW;
    since += n + HW * W;
    total += n;
    inuse += n;
    if (inuse > peak) peak = inuse;
    return h + HW;
}

void *ty_gcalloc(long n)
{
    void *p = gcnew(n, 1);
    memset(p, 0, n < 1 ? 1 : n);
    return p;
}

void *ty_gcleaf(long n) { return gcnew(n, 0); }

/* a scanned block whose fin(p) runs when it is freed */
void *ty_gcfin(long n, void (*fin)(void *))
{
    long k;
    for (k = 2; k < nfins && fins[k] != fin; k++) ;
    if (k == nfins) {
        if (k == NFIN) ty_fatal("MemoryError", "too many kinds of finalizers");
        fins[nfins++] = fin;
    }
    void *p = gcnew(n, k);
    memset(p, 0, n < 1 ? 1 : n);
    return p;
}

/* ---- sorting the table ---- */
static void msortp(long **v, long **tmp, long n)
{
    if (n < 2) return;
    long h = n / 2, i = 0, j = h, k = 0;
    msortp(v, tmp, h);
    msortp(v + h, tmp, n - h);
    while (i < h && j < n) tmp[k++] = v[j] < v[i] ? v[j++] : v[i++];
    while (i < h) tmp[k++] = v[i++];
    while (j < n) tmp[k++] = v[j++];
    memcpy(v, tmp, n * sizeof *v);
}

/* the blocks since the last collection are sorted, then merged with
 * the rest (sorted by the last sweep) */
static void sort_blocks(void)
{
    long n = nblk, i = 0, j = nsorted, k = 0, **tmp = spare;
    if (nsorted == n) return;
    msortp(blk + nsorted, tmp, n - nsorted);
    while (i < nsorted && j < n) tmp[k++] = blk[j] < blk[i] ? blk[j++] : blk[i++];
    while (i < nsorted) tmp[k++] = blk[i++];
    while (j < n) tmp[k++] = blk[j++];
    spare = blk;
    blk = tmp;
    nsorted = n;
}

/* ---- marking ---- */
static void mark(long w)
{
    long a = 0, b = nblk - 1;
    if (w <= below || w >= above) return;
    while (a < b) {                 /* the last block whose header is at or below w */
        long m = (a + b + 1) / 2;
        if ((long)(blk[m] - HW) <= w) a = m;
        else b = m - 1;
    }
    long *p = blk[a];
    if (w < (long)(p - HW) || w > (long)((char *)p + p[-2])) return;
    if (p[-1] >= MARK) return;
    p[-1] += MARK;
    if (p[-1] == MARK) return;      /* a leaf: nothing inside to follow */
    if (nmark == capmark) mstack = grow(mstack, nmark + 1, &capmark, sizeof *mstack);
    mstack[nmark++] = p;
}

/* most words are no address of a block: test the range here, without
 * a call (data and bss can be large: the crypto port's tables) */
static void scan(long *a, long *b)
{
    long lo = below, hi = above;
    for (; a < b; a++) {
        long w = *a;
        if (w > lo && w < hi) mark(w);
    }
}

static void drain(void)
{
    while (nmark > 0) {
        long *p = mstack[--nmark];
        scan(p, p + p[-2] / W);
    }
}

/* the stack from this frame up: the caller's jmp_buf holds the
 * callee-saved registers */
static void scan_stack(void)
{
    long here = 0;
    scan(&here, stacktop);
}

static void poison(long *p)
{
    char *c = (char *)p;
    for (long i = 0; i < p[-2]; i++) c[i] = (char)-9841;
}

static void sweep(void)
{
    long j = 0;
    live = 0;
    for (long i = 0; i < nblk; i++) {
        long *p = blk[i];
        if (p[-1] >= MARK) {
            p[-1] -= MARK;
            live += p[-2];
            blk[j++] = p;
            continue;
        }
        if (p[-1] >= 2) fins[p[-1]](p);
        if (stress) poison(p);
        nfreed++;
        free(p - HW);
    }
    nblk = nsorted = j;
    inuse = live;
}

void ty_gccollect(void)
{
    jmp_buf jb;
    if (!stacktop || busy) return;
    busy = 1;
    ncoll++;
    setjmp(jb);
    sort_blocks();
    if (nblk) {
        below = (long)(blk[0] - HW) - 1;
        above = (long)((char *)blk[nblk - 1] + blk[nblk - 1][-2]) + 1;
        scan(_data, _end);
        scan_stack();
        drain();
        sweep();
    }
    since = 0;
    trigger = live > GCMIN ? live : GCMIN;
    if (stats > 1) {
        char buf[80];
        snprintf(buf, sizeof buf, "%ld blocks live, ", nblk);
        write(2, buf, strlen(buf));
        stats_out();
    }
    busy = 0;
}
