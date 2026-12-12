# KQUEUE(2)

## NAME

kqueue, kevent - wait for events on many descriptors

## SYNOPSIS

    #include <sys/event.h>

    int kqueue(void);
    int kevent(int kq, const struct kevent *changelist, int nchanges,
               struct kevent *eventlist, int nevents, const struct timespec *timeout);
    EV_SET(&kev, ident, filter, flags, fflags, data, udata);

## DESCRIPTION

**kqueue** makes a queue of interests, kept in the kernel, and returns
a descriptor for it. **kevent** first applies *nchanges* changes from
*changelist*, then waits for up to *nevents* ready ones and writes them
to *eventlist*: a program with thousands of descriptors names each
once, instead of handing poll(2) the whole array on every call.

    struct kevent {
        uintptr_t ident;    /* the descriptor */
        short filter;       /* EVFILT_READ, EVFILT_WRITE */
        unsigned short flags;
        unsigned int fflags;
        intptr_t data;
        void *udata;        /* the caller's, handed back */
    };

A note is a descriptor and a filter: **EVFILT_READ** is ready when a
read would not block (data, a connection to accept, the other end
gone), **EVFILT_WRITE** when a write would not. Pipes, sockets,
terminals and devices work as with poll(2). The flags of a change:

- **EV_ADD**: add the note, or change it (its flags and udata).
- **EV_DELETE**: remove it. **EV_ENABLE**, **EV_DISABLE**: keep it but
  report it or not.
- **EV_ONESHOT**: report it once, then remove it.
- **EV_CLEAR**: report it when it becomes ready, not again while it
  stays ready (edge-triggered); without it a note is reported on every
  call while ready (level-triggered).
- **EV_DISPATCH**: disable it once reported.
- **EV_RECEIPT**: answer the change in *eventlist* (EV_ERROR, data 0).

A reported event carries the note's ident, filter, flags and udata, and
**EV_EOF** when the other end is gone. A change that fails comes back
in *eventlist* with **EV_ERROR** and the errno in *data* when there is
room, else kevent fails with it. A note goes away when its descriptor
is closed.

*timeout* NULL waits as long as it takes; a zero timeout does not wait.

## EXIT STATUS

kqueue: the descriptor. kevent: the number of events written to
*eventlist*; -1 and `errno` on failure.

### Errors

- **EBADF**: *kq* is not a kqueue, or a change names no open descriptor.
- **EINVAL**: an unknown filter, a negative count.
- **ENOENT**: a change for a note that is not there.
- **EFAULT**: an address outside the process.
- **ENOMEM**: no memory for more notes.

## STANDARDS

From FreeBSD's and OpenBSD's kqueue, with only the read and write
filters; no EVFILT_TIMER, EVFILT_SIGNAL, EVFILT_PROC or EVFILT_VNODE,
no fflags. A kqueue in poll(2) is never ready. kevent looks only at
the notes on the queue's ready list: a note that is not ready waits on
its file's wakeup channels, and a wakeup puts it back on the list, so
idle descriptors cost nothing per call. A file whose channels are not
known (a regular file) is looked at on every call.

## SEE ALSO

poll(2), pipe(2), socket(2)
