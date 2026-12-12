/* Each server creates its queue after fork. */
#include "events.h"
#include <stdlib.h>

#ifdef __trinix__
#include <errno.h>
#include <sys/event.h>
#include <time.h>

static int kq = -1;
static struct slot {
    struct watch *watch;
    int fd, current, wanted;
} *slots;
static struct kevent *changes, *events;
static int count, capacity;

int event_add(struct watch *w, int fd, int interest)
{
    if (kq < 0 && (kq = kqueue()) < 0) return -1;
    if (count == capacity) {
        int n = capacity ? capacity * 2 : 32;
        struct slot *s = realloc(slots, n * sizeof *s);
        if (!s) return -1;
        slots = s;
        struct kevent *p = realloc(changes, 2 * n * sizeof *p);
        if (!p) return -1;
        changes = p;
        p = realloc(events, 2 * n * sizeof *p);
        if (!p) return -1;
        events = p;
        capacity = n;
    }
    w->ready = 0;
    w->index = count;
    struct slot *s = &slots[count++];
    s->watch = w;
    s->fd = fd;
    s->current = 0;
    s->wanted = interest;
    return 0;
}

void event_modify(struct watch *w, int interest)
{
    slots[w->index].wanted = interest;
}

void event_remove(struct watch *w)
{
    /* close drops the kernel notes. Discard unsubmitted changes too. */
    int i = w->index;
    if (i != --count) {
        slots[i] = slots[count];
        slots[i].watch->index = i;
    }
}

int event_wait(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = ms % 1000 * 1000000;
    int n = 0;
    for (int i = 0; i < count; i++) {
        struct slot *s = &slots[i];
        s->watch->ready = 0;
        if (s->current == s->wanted) continue;
        for (int bit = EV_READ; bit <= EV_WRITE; bit *= 2) {
            if ((s->wanted & bit) == (s->current & bit)) continue;
            EV_SET(&changes[n++], s->fd, bit == EV_READ ? EVFILT_READ : EVFILT_WRITE,
                   (s->wanted & bit) ? EV_ADD : EV_DELETE, 0, 0, s->watch);
        }
        s->current = s->wanted;
    }
    int r = kevent(kq, changes, n, events, 2 * count, ms < 0 ? 0 : &ts);
    for (int i = 0; i < r; i++) {
        struct kevent *e = &events[i];
        if (e->flags & EV_ERROR) { errno = e->data; return -1; }
        struct watch *w = e->udata;
        w->ready |= e->filter == EVFILT_READ ? EV_READ : EV_WRITE;
        if (e->flags & EV_EOF) w->ready |= EV_END;
    }
    return r;
}

#else
#include <poll.h>

static struct pollfd *fds;
static struct watch **watches;
static int count, capacity;

void event_modify(struct watch *w, int interest)
{
    int mask = 0;
    if (interest & EV_READ) mask |= POLLIN;
    if (interest & EV_WRITE) mask |= POLLOUT;
    fds[w->index].events = mask;
}

int event_add(struct watch *w, int fd, int interest)
{
    if (count == capacity) {
        int n = capacity ? capacity * 2 : 32;
        struct pollfd *p = realloc(fds, n * sizeof *fds);
        if (!p) return -1;
        fds = p;
        struct watch **q = realloc(watches, n * sizeof *watches);
        if (!q) return -1;
        watches = q;
        capacity = n;
    }
    w->index = count;
    w->ready = 0;
    watches[count] = w;
    fds[count++].fd = fd;
    event_modify(w, interest);
    return 0;
}

void event_remove(struct watch *w)
{
    int i = w->index;
    count--;
    if (i != count) {
        fds[i] = fds[count];
        watches[i] = watches[count];
        watches[i]->index = i;
    }
}

int event_wait(int ms)
{
    int n = poll(fds, count, ms);
    if (n < 0) return n;
    for (int i = 0; i < count; i++) {
        int bits = fds[i].revents, ready = 0;
        if (bits & POLLIN) ready |= EV_READ;
        if (bits & POLLOUT) ready |= EV_WRITE;
        if (bits & (POLLHUP | POLLERR | POLLNVAL)) ready |= EV_END;
        watches[i]->ready = ready;
    }
    return n;
}
#endif
