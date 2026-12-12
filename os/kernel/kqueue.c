/* kqueue.c - kqueue(2) and kevent(2): an interest list per kqueue,
 * kept in the kernel, so a program with thousands of descriptors names
 * them once and gets back only the ready ones.
 *
 * A note is (descriptor, filter) with its flags and the caller's udata.
 * The notes live in an array whose indices never change (a freed one
 * goes on a free list), found by descriptor through a table indexed by
 * fd. kevent looks only at the notes on the queue's ready list, never at
 * all of them:
 *
 * - a new or changed note goes on the ready list, to be looked at;
 * - a note found not ready leaves it and watches its file's wakeup
 *   channels (dev.c poll_chans) in a table of watches by channel;
 * - wakeup(chan) (proc.c) calls kq_wake, which puts the notes watching
 *   chan back on their ready lists and wakes the kqueues' sleepers;
 * - a reported note stays on the list (level-triggered: looked at on the
 *   next call), or watches again (EV_CLEAR), or goes (EV_ONESHOT), or is
 *   disabled (EV_DISPATCH).
 *
 * A file whose channels are not known stays on the list always, and a
 * kevent with such a note sleeps for any wakeup, as poll() does. All of
 * it runs under the kernel lock. A watch names its note by index and a
 * serial number, so one left behind by a freed or moved note is dropped
 * when found. A file is told from a later file in the same slot by its
 * serial (f->serial): a descriptor closed and reused between two calls. */
#include "kernel.h"
#include <sys/event.h>

struct knote {
    long fd;
    struct file *fp;                    /* the file fd named when the note was made */
    unsigned long serial;               /* fp's serial then */
    unsigned long id;                   /* this note's own serial: watches name it */
    long udata;
    short filter;
    unsigned short flags;
    char used, disabled, reported, queued, watched, always;
    unsigned long seq;                  /* EV_CLEAR: its channels' wakeups when last reported */
    int next, prev;                     /* the ready list, or (next) the free list; -1 none */
};

struct kqueue {
    struct knote *notes;
    long n, cap, pages;                 /* notes used up to n (some free), room for cap */
    int free;                           /* the free list's head */
    int head, tail;                     /* the ready list */
    int *byfd;                          /* [fd * 2 + (filter == EVFILT_WRITE)]: note + 1, 0 none */
    long nbyfd, byfd_pages;
    long nalways;                       /* notes with unknown channels */
};

/* the watches: a note waits on a channel. Entries come from frames,
 * carved into a free list; a hash by channel finds them. */
struct kwatch {
    long chan;
    struct kqueue *q;
    long idx;
    unsigned long id;
    struct kwatch *next;
};
#define KW_HASH 1024
static struct kwatch *kw_hash[KW_HASH], *kw_free;
long kq_watches;                        /* watches in the hash: wakeup skips kq_wake at 0 */
static unsigned long kn_ids;

static long kq_pages(long bytes) { return (bytes + PAGE - 1) / PAGE; }
static void pages_free(void *p, long pages) { for (long k = 0; k < pages; k++) frame_unref(V2P(p) / PAGE + k); }
static int kw_slot(long chan) { return (int)((unsigned long)chan % KW_HASH); }

/* a bigger copy of an array in frames: 0 when there is no memory */
static void *grow(void *old, long oldbytes, long *pages, long bytes)
{
    long np = kq_pages(bytes);
    char *p = frames_alloc((int)np);
    if (!p) return 0;
    kmemset(p, 0, np * PAGE);
    if (old) { kmemcpy(p, (char *)old, oldbytes); pages_free(old, *pages); }
    *pages = np;
    return p;
}

static struct kwatch *kw_alloc(void)
{
    if (!kw_free) {
        char *p = frames_alloc(1);
        if (!p) return 0;
        for (long k = 0; k + (long)sizeof(struct kwatch) <= PAGE; k += sizeof(struct kwatch)) {
            struct kwatch *w = (struct kwatch *)(p + k);
            w->next = kw_free;
            kw_free = w;
        }
    }
    struct kwatch *w = kw_free;
    kw_free = w->next;
    return w;
}

static void kw_put(struct kwatch *w) { w->next = kw_free; kw_free = w; kq_watches--; }

static struct knote *kw_note(struct kwatch *w)
{
    struct kqueue *q = w->q;
    if (w->idx >= q->n) return 0;
    struct knote *kn = &q->notes[w->idx];
    return kn->used && kn->id == w->id ? kn : 0;
}

/* ---- the ready list ---- */
static void rq_push(struct kqueue *q, struct knote *kn)
{
    if (kn->queued) return;
    int i = (int)(kn - q->notes);
    kn->queued = 1;
    kn->next = -1;
    kn->prev = q->tail;
    if (q->tail >= 0) q->notes[q->tail].next = i; else q->head = i;
    q->tail = i;
}

static void rq_unlink(struct kqueue *q, struct knote *kn)
{
    if (!kn->queued) return;
    if (kn->prev >= 0) q->notes[kn->prev].next = kn->next; else q->head = kn->next;
    if (kn->next >= 0) q->notes[kn->next].prev = kn->prev; else q->tail = kn->prev;
    kn->queued = 0;
}

/* wakeup(chan): the notes watching chan to their ready lists, their
 * kqueues' sleepers woken. wakeup((long)q) comes back here, but no
 * watch is ever on a kqueue's own address, so it changes no chain. */
void kq_wake(long chan)
{
    struct kqueue *wake[16];
    int nw = 0;
    struct kwatch **pp = &kw_hash[kw_slot(chan)];
    while (*pp) {
        struct kwatch *w = *pp;
        if (w->chan != chan) { pp = &w->next; continue; }
        *pp = w->next;
        struct knote *kn = kw_note(w);
        if (kn && kn->watched) {
            kn->watched = 0;
            rq_push(w->q, kn);
            int seen = 0;
            for (int k = 0; k < nw; k++) seen |= wake[k] == w->q;
            if (!seen) { if (nw < 16) wake[nw++] = w->q; else wakeup((long)w->q); }
        }
        kw_put(w);
    }
    for (int k = 0; k < nw; k++) wakeup((long)wake[k]);
}

/* drop watches: of queue q (q 0: every stale one) */
static void kw_sweep(struct kqueue *q)
{
    for (int s = 0; s < KW_HASH; s++)
        for (struct kwatch **pp = &kw_hash[s]; *pp;) {
            struct kwatch *w = *pp;
            struct knote *kn = q ? 0 : kw_note(w);
            if (q ? w->q == q : !kn || !kn->watched) { *pp = w->next; kw_put(w); }
            else pp = &w->next;
        }
}

/* the note is not ready: watch its channels, or (not known) stay listed */
static void kq_watch(struct kqueue *q, struct knote *kn)
{
    if (kn->watched || kn->always) { if (kn->always) rq_push(q, kn); return; }
    long save[NPCHAN];
    int n0 = cur->npchan, ok = 1;
    kmemcpy((char *)save, (char *)cur->pchan, sizeof save);
    cur->npchan = 0;
    poll_chans(kn->fd);
    int k = cur->npchan;
    long c[NPCHAN];
    if (k > 0) kmemcpy((char *)c, (char *)cur->pchan, k * (long)sizeof(long));
    kmemcpy((char *)cur->pchan, (char *)save, sizeof save);
    cur->npchan = n0;
    if (k < 0) ok = 0;
    for (int j = 0; j < k && ok; j++) {
        struct kwatch *w = kw_alloc();
        if (!w) { kw_sweep(0); w = kw_alloc(); }
        if (!w) { ok = 0; break; }
        w->chan = c[j];
        w->q = q;
        w->idx = kn - q->notes;
        w->id = kn->id;
        w->next = kw_hash[kw_slot(c[j])];
        kw_hash[kw_slot(c[j])] = w;
        kq_watches++;
    }
    if (ok) { kn->watched = 1; return; }
    kn->always = 1;                     /* channels not known, or no memory for the watches */
    q->nalways++;
    rq_push(q, kn);
}

/* the wakeups so far on fd's channels (proc.c wseq), to tell new
 * activity on a file that stayed ready (EV_CLEAR); -1 when not known */
static unsigned long kq_seq(long fd)
{
    long save[NPCHAN];
    int n0 = cur->npchan;
    kmemcpy((char *)save, (char *)cur->pchan, sizeof save);
    cur->npchan = 0;
    poll_chans(fd);
    unsigned long s = 0;
    if (cur->npchan < 0) s = (unsigned long)-1;
    else for (int j = 0; j < cur->npchan; j++) s += wseq[WSEQ_SLOT(cur->pchan[j])];
    kmemcpy((char *)cur->pchan, (char *)save, sizeof save);
    cur->npchan = n0;
    return s;
}

/* ---- notes ---- */
static int *byfd_slot(struct kqueue *q, long fd, int filter)
{
    long i = fd * 2 + (filter == EVFILT_WRITE);
    return i < q->nbyfd ? &q->byfd[i] : 0;
}

static struct knote *kq_find(struct kqueue *q, long fd, int filter)
{
    int *s = byfd_slot(q, fd, filter);
    return s && *s ? &q->notes[*s - 1] : 0;
}

static void kq_drop(struct kqueue *q, struct knote *kn)
{
    rq_unlink(q, kn);
    int *s = byfd_slot(q, kn->fd, kn->filter);
    if (s) *s = 0;
    if (kn->always) q->nalways--;
    kn->used = 0;                       /* its watches go when found (kw_note) */
    kn->next = q->free;
    q->free = (int)(kn - q->notes);
}

static struct knote *kq_new(struct kqueue *q, long fd, int filter)
{
    long need = fd * 2 + 2;
    if (need > q->nbyfd) {
        long nb = q->nbyfd ? q->nbyfd : 64;
        while (nb < need) nb *= 2;
        int *t = (int *)grow(q->byfd, q->nbyfd * (long)sizeof(int), &q->byfd_pages, nb * (long)sizeof(int));
        if (!t) return 0;
        q->byfd = t;
        q->nbyfd = nb;
    }
    int i = q->free;
    if (i >= 0) q->free = q->notes[i].next;
    else {
        if (q->n == q->cap) {
            long ncap = q->cap ? q->cap * 2 : PAGE / (long)sizeof(struct knote);
            struct knote *t = (struct knote *)grow(q->notes, q->n * (long)sizeof(struct knote), &q->pages,
                                                   ncap * (long)sizeof(struct knote));
            if (!t) return 0;
            q->notes = t;
            q->cap = ncap;
        }
        i = (int)q->n++;
    }
    struct knote *kn = &q->notes[i];
    kmemset((char *)kn, 0, sizeof *kn);
    kn->used = 1;
    kn->id = ++kn_ids;
    kn->fd = fd;
    kn->filter = (short)filter;
    kn->next = kn->prev = -1;
    *byfd_slot(q, fd, filter) = i + 1;
    return kn;
}

void kqueue_close(struct file *f)
{
    struct kqueue *q = f->kq;
    if (!q) return;
    kw_sweep(q);
    if (q->notes) pages_free(q->notes, q->pages);
    if (q->byfd) pages_free(q->byfd, q->byfd_pages);
    frame_unref(V2P(q) / PAGE);
    f->kq = 0;
}

long sys_kqueue(void)
{
    struct file *f = file_alloc();
    if (!f) return -ENFILE;
    struct kqueue *q = (struct kqueue *)frames_alloc(1);
    if (!q) { file_close(f); return -ENOMEM; }
    kmemset((char *)q, 0, sizeof *q);
    q->free = q->head = q->tail = -1;
    f->type = FD_KQUEUE;
    f->readable = 1;
    f->kq = q;
    long fd = fdalloc(f);
    if (fd < 0) file_close(f);
    return fd;
}

static int stale(struct knote *kn)
{
    struct file *fp = fd_get(cur->tg, kn->fd);
    return fp != kn->fp || fp->serial != kn->serial;
}

static long kq_change(struct kqueue *q, struct kevent *ev)
{
    if (ev->filter != EVFILT_READ && ev->filter != EVFILT_WRITE) return -EINVAL;
    long fd = (long)ev->ident;
    struct knote *kn = fd >= 0 ? kq_find(q, fd, ev->filter) : 0;
    if (kn && stale(kn)) { kq_drop(q, kn); kn = 0; }   /* the fd was closed (and maybe reused) */
    if (ev->flags & EV_ADD) {
        struct file *fp = fd >= 0 ? fd_get(cur->tg, fd) : 0;
        if (!fp) return -EBADF;
        if (!kn && !(kn = kq_new(q, fd, ev->filter))) return -ENOMEM;
        kn->fp = fp;
        kn->serial = fp->serial;
        kn->flags = ev->flags & (EV_ONESHOT | EV_CLEAR | EV_DISPATCH);
        kn->udata = (long)ev->udata;
        kn->disabled = (ev->flags & EV_DISABLE) != 0;
        kn->reported = 0;
        rq_push(q, kn);
        return 0;
    }
    if (!kn) return -ENOENT;
    if (ev->flags & EV_DELETE) { kq_drop(q, kn); return 0; }
    if (ev->flags & EV_ENABLE) { kn->disabled = 0; kn->reported = 0; rq_push(q, kn); }
    if (ev->flags & EV_DISABLE) kn->disabled = 1;
    return 0;
}

long sys_kevent(long kqfd, long va)
{
    struct file *f = fd_get(cur->tg, kqfd);
    if (!f || f->type != FD_KQUEUE) return -EBADF;
    struct kqueue *q = f->kq;
    struct kevent_args a;
    struct kevent ev;
    if (copyin(cur, (char *)&a, va, sizeof a) < 0) return -EFAULT;
    if (a.nchanges < 0 || a.nevents < 0) return -EINVAL;
    long out = 0;
    if (!restarted)                             /* a sleep's rerun: the changes are in already */
        for (long i = 0; i < a.nchanges; i++) {
            if (copyin(cur, (char *)&ev, a.changelist + i * (long)sizeof ev, sizeof ev) < 0) return -EFAULT;
            long r = kq_change(q, &ev);
            if (r < 0 || (ev.flags & EV_RECEIPT)) {
                if (out >= a.nevents) { if (r < 0) return r; continue; }
                ev.flags = EV_ERROR;
                ev.data = r < 0 ? -r : 0;
                if (copyout(cur, a.eventlist + out * (long)sizeof ev, (char *)&ev, sizeof ev) < 0) return -EFAULT;
                out++;
            }
        }
    if (out) return out;                        /* receipts and errors come back alone, as on the BSDs */
    /* the ready list, once round: a note put back (level-triggered,
     * channels not known) waits for the next call */
    int last = q->tail;
    for (int i = q->head; i >= 0 && out < a.nevents;) {
        struct knote *kn = &q->notes[i];
        int nexti = i == last ? -1 : kn->next;
        rq_unlink(q, kn);
        i = nexti;
        if (stale(kn)) { kq_drop(q, kn); continue; }       /* closed */
        if (kn->disabled) continue;                         /* EV_ENABLE lists it again */
        long want = kn->filter == EVFILT_READ ? POLLIN : POLLOUT;
        long r = poll_ready(kn->fd, want);
        int ready = (r & (want | POLLHUP | POLLERR)) != 0;
        unsigned long seq = 0;
        int quiet = 0;                          /* EV_CLEAR: still ready, nothing new since reported */
        if (!ready) kn->reported = 0;
        else if (kn->flags & EV_CLEAR) {
            seq = kq_seq(kn->fd);
            quiet = kn->reported && seq == kn->seq && seq != (unsigned long)-1;
        }
        if (!ready || quiet) { kq_watch(q, kn); continue; }
        kmemset((char *)&ev, 0, sizeof ev);
        ev.ident = (uintptr_t)kn->fd;
        ev.filter = kn->filter;
        ev.flags = (unsigned short)(kn->flags | ((r & POLLHUP) ? EV_EOF : 0));
        ev.udata = (void *)kn->udata;
        if (copyout(cur, a.eventlist + out * (long)sizeof ev, (char *)&ev, sizeof ev) < 0) {
            rq_push(q, kn);
            return -EFAULT;
        }
        out++;
        kn->reported = 1;
        kn->seq = seq;
        if (kn->flags & EV_ONESHOT) kq_drop(q, kn);
        else if (kn->flags & EV_DISPATCH) kn->disabled = 1;
        else if (kn->flags & EV_CLEAR) kq_watch(q, kn);
        else rq_push(q, kn);                    /* level-triggered: looked at again next call */
    }
    if (out || a.timeout_ms == 0 || a.nevents == 0 || (restarted && cur->timedout)) {
        cur->timedout = 0;
        cur->wake = 0;
        return out;
    }
    if (a.timeout_ms > 0 && !cur->wake) cur->wake = clock_ms() + a.timeout_ms;
    if (q->nalways) {                           /* a file with unknown channels: any wakeup */
        cur->npchan = -1;
        sleep_on(POLL_CHAN);
    } else sleep_on((long)q);                   /* kq_wake wakes the queue */
    return 0;
}
