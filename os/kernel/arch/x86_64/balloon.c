/* virtio-balloon. PFNs and bookkeeping live outside the frames the
 * host may discard. All changes to the stack and queues hold the BKL. */
#include "../../kernel.h"
#ifdef __x86_64__
#include "virtio.h"

#define STATS 2
#define DEFLATE_OOM 4
#define FREE_PAGE_HINT 8
#define REPORTING 32
#define BATCH 256
#define RUN 512                         /* 2 MiB */
#define RESERVE 2048                    /* leave room for kernel allocations */

static struct vio dev;
static struct vioq inflate, deflate, stats, report;
static unsigned int *stack;
static long actual, retry;
static char statbuf[60];                /* six packed u16 tag, u64 value pairs */
char *reportable;                       /* since last reported, freed by the guest */
static long scan, pending, next_scan;

static void submit(struct vioq *q, long pa, long len, int flags)
{
    q->desc[0].addr = pa;
    q->desc[0].len = len;
    q->desc[0].flags = flags;
    q->avail[2 + q->avail[1] % q->qsz] = 0;
    q->avail[1]++;
    vio_notify(&dev, q);
}

/* A change of size is synchronous so allocation can reclaim pages
 * even on the last free frame. If the host stalls, keep the pages
 * and the descriptor pinned and stop issuing changes. */
static int stalled;
static void resize(long delta)
{
    struct vioq *q = delta > 0 ? &inflate : &deflate;
    long at = actual, n = 0;
    if (delta > 0) {
        while (n < delta && frames_free() > RESERVE) {
            long f = frame_alloc_raw();
            if (!f) break;
            stack[at + n++] = f;
        }
    } else {
        n = -delta;
        at -= n;
    }
    if (!n) return;
    submit(q, V2P((char *)(stack + at)), n * 4, 0);
    long start = clock_ms();
    while (q->usedf[1] == q->last_used) {
        if (clock_ms() - start > 100) {
            stalled = 1;
            kprintf("balloon: stalled queue %d\n", q->idx);
            return;
        }
    }
    VQ_SEEN(*q);
    if (delta < 0) {
        for (long i = at; i < actual; i++) {
            long f = stack[i];
            frame_unref(f);
            if (reportable) reportable[f] = 0;   /* already discarded */
        }
        actual = at;
    } else actual += n;
    vio_cfg_write32(&dev, 4, actual);
}

void balloon_pressure(long need)
{
    if (!actual || stalled || !(dev.feat & DEFLATE_OOM)) return;
    retry = clock_ms() + 5000;
    while (frames_free() < need && actual && !stalled)
        resize(actual > BATCH ? -BATCH : -actual);
}

static void stat_put(int i, int tag, long value)
{
    char *p = statbuf + 10 * i;
    p[0] = tag;
    p[1] = 0;
    kmemcpy(p + 2, (char *)&value, 8);
}

static void statistics(void)
{
    long free = frames_free() * PAGE;
    stat_put(0, 0, 0);                  /* swap in */
    stat_put(1, 1, 0);                  /* swap out */
    stat_put(2, 4, free);
    stat_put(3, 5, nframes * PAGE);
    stat_put(4, 6, free);               /* available: the cache is fixed */
    stat_put(5, 7, nbuf * PAGE);
    submit(&stats, V2P(statbuf), sizeof statbuf, 0);
}

/* One outstanding run, at most 16 MiB. A slow device keeps that run
 * reserved across sleeps. Never touch the pages to report them. */
static void discard(long now)
{
    if (pending) {
        if (report.usedf[1] == report.last_used) return;
        VQ_SEEN(report);
        for (long f = scan - pending; f < scan; f++) {
            frame_unref(f);
            reportable[f] = 0;
        }
        pending = 0;
    }
    if (now < next_scan) return;
    while (scan + RUN <= nframes) {
        long start = scan;
        scan += RUN;
        if (!frames_claim(start, RUN)) continue;
        while (scan - start < 8 * RUN && scan + RUN <= nframes && frames_claim(scan, RUN))
            scan += RUN;
        pending = scan - start;
        submit(&report, start * PAGE, pending * PAGE, VD_WRITE);
        return;
    }
    scan = 0;
    next_scan = now + 2000;
}

static void worker(void)
{
    for (;;) {
        long now = clock_ms();
        vio_ack(&dev);
        long delta = vio_cfg_read(&dev, 0, 4) - actual;
        if (!stalled && (delta < 0 || (delta > 0 && now >= retry)))
            resize(delta > BATCH ? BATCH : delta < -BATCH ? -BATCH : delta);
        if (reportable) discard(now);
        if ((dev.feat & STATS) && stats.usedf[1] != stats.last_used) {
            VQ_SEEN(stats);
            statistics();
        }
        int busy = pending || (!stalled && (delta < 0 || (delta > 0 && frames_free() > RESERVE)));
        ksleep_until((long)&dev, clock_ms() + (busy ? 10 : 200));
    }
}

void balloon_init(void)
{
    if (vio_find(&dev, 0x1002, 0x1045) || vio_begin(&dev, STATS | DEFLATE_OOM | REPORTING)) return;
    if (vio_queue_setup(&dev, &inflate, 0) || vio_queue_setup(&dev, &deflate, 1)) return;
    if ((dev.feat & STATS) && vio_queue_setup(&dev, &stats, 2)) return;
    /* QEMU creates the hint queue only when it offers that feature,
     * even if we decline it. Reporting follows it when present. */
    int idx = (vio_offered(&dev) & FREE_PAGE_HINT) ? 4 : 3;
    if ((dev.feat & REPORTING) && vio_queue_setup(&dev, &report, idx)) return;
    stack = (unsigned int *)frames_alloc((nframes * 4 + PAGE - 1) / PAGE);
    if (!stack || !kthread_start(worker, "balloon")) return;
    if (dev.feat & REPORTING) reportable = frames_alloc((nframes + PAGE - 1) / PAGE);
    vio_ready(&dev);
    if (dev.feat & STATS) statistics();
    kprintf("balloon: stats %d, pressure deflate %d, reporting %d\n",
            !!(dev.feat & STATS), !!(dev.feat & DEFLATE_OOM), reportable != 0);
}
#endif
