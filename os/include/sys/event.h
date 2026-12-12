/* sys/event.h - kqueue(2) and kevent(2), as the BSDs have them: an
 * interest list kept in the kernel, which hands back only what is ready.
 * trinix has the read and write filters (descriptors: pipes, sockets,
 * terminals, devices), level-triggered by default, EV_CLEAR, EV_ONESHOT,
 * EV_DISPATCH and EV_RECEIPT. Shared by the kernel and libc. */
#ifndef _SYS_EVENT_H
#define _SYS_EVENT_H

#include <stdint.h>

struct kevent {
    uintptr_t ident;            /* the descriptor */
    short filter;               /* EVFILT_READ or EVFILT_WRITE */
    unsigned short flags;       /* EV_* */
    unsigned int fflags;        /* none yet: 0 */
    intptr_t data;              /* EV_ERROR: the errno; else 0 */
    void *udata;                /* the caller's, handed back */
};

#define EVFILT_READ  (-1)
#define EVFILT_WRITE (-2)

#define EV_ADD      0x0001
#define EV_DELETE   0x0002
#define EV_ENABLE   0x0004
#define EV_DISABLE  0x0008
#define EV_ONESHOT  0x0010      /* reported once, then deleted */
#define EV_CLEAR    0x0020      /* reported when it becomes ready, not while it stays so */
#define EV_RECEIPT  0x0040      /* every change answered in the event list */
#define EV_DISPATCH 0x0080      /* disabled once reported */
#define EV_ERROR    0x4000
#define EV_EOF      0x8000      /* the other end is gone (POLLHUP) */

#define EV_SET(kevp, a, b, c, d, e, f) do { struct kevent *ev_ = (kevp); ev_->ident = (a); \
    ev_->filter = (b); ev_->flags = (c); ev_->fflags = (d); ev_->data = (e); ev_->udata = (f); } while (0)

struct timespec;
int kqueue(void);
int kevent(int kq, const struct kevent *changelist, int nchanges, struct kevent *eventlist, int nevents,
           const struct timespec *timeout);

/* the system call's one argument block (libc fills it) */
struct kevent_args {
    long changelist, nchanges, eventlist, nevents;
    long timeout_ms;            /* -1: wait as long as it takes */
};

#endif
