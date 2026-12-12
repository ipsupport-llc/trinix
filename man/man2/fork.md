# FORK(2)

## NAME

fork - make a copy of the calling process

## SYNOPSIS

    #include <unistd.h>

    int fork(void);

## DESCRIPTION

**fork** makes a new process, the child, whose memory is a copy of the
caller's (the pages below the break and the stack). The pages are not
copied at the fork: both processes share them read-only, and the first
write to one gives the writer a copy of its own (copy-on-write); the
program's text stays shared. The child has:

- a new pid; its parent is the caller;
- copies of the caller's descriptors, which share the open files and
  their offsets, with the same close-on-exec flags, and the same
  RLIMIT_NOFILE limits;
- the same real, effective and saved user and group ids, umask,
  process group, session, controlling terminal, working directory,
  signal handlers and core-dump setting.

The child does not inherit pending signals, an alarm, record locks, or
the caller's CPU time.

Only the calling thread is copied: the child of a threaded process has
one thread. libc takes its malloc and stdio locks around the call so
the child finds them free, and runs the handlers registered with
`pthread_atfork`.

## EXIT STATUS

In the parent, the child's pid; in the child, 0. On failure -1 and
`errno`; no child is made.

### Errors

- **ENOMEM**: no free process slot (the system has 64, threads
  included), or not enough memory for the copy or the descriptor
  table.

## STANDARDS

POSIX.1, except that a full process table gives ENOMEM, not EAGAIN.
There is no vfork. Writable pages are copied at once, not copy on
write; the read-only text pages are shared.

## SEE ALSO

execve(2), wait(2), _exit(2), getpid(2), thread_create(2), sh(1)
