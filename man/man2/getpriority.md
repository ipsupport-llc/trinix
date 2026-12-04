# GETPRIORITY(2)

## NAME

getpriority, setpriority, nice - nice values: how much of the processor a process asks for

## SYNOPSIS

    #include <sys/resource.h>

    #define PRIO_PROCESS 0
    #define PRIO_PGRP    1
    #define PRIO_USER    2
    int getpriority(int which, int who);
    int setpriority(int which, int who, int prio);

    #include <unistd.h>

    int nice(int inc);

    int _getpriority(int which, int who);   /* the call, 78: 20 - the value */

## DESCRIPTION

Every process has a nice value from -20 to 19, 0 at first. A higher
value asks for a smaller share of the processor. fork(2) passes it to
the child and execve(2) keeps it; the threads of a process share it.

*which* and *who* name the processes: `PRIO_PROCESS` the process with
pid *who*, `PRIO_PGRP` the processes of group *who*, `PRIO_USER` those
whose real user id is *who*; a *who* of 0 means the caller's own pid,
group or real user id.

**getpriority** returns the lowest nice value among those processes.
**setpriority** sets theirs to *prio*, taken into -20..19. A process
may change a nice value of a process whose real or effective user id
is its own effective one; only root may lower a value.

**nice** adds *inc* to the caller's nice value and returns the new
one, kept within -20..19.

The scheduler (os/kernel/proc.c) is round robin. When the processes
that want to run have different nice values, one whose value is d above
the lowest of them waits d/2 ticks (of 10 ms) after each turn before it
can be picked again, unless nothing else wants to run. So at 19 beside
processes at 0 a process gets about one tick in nine; at equal values
the order is plain round robin, as it is while no value other than 0
has ever been set.

## EXIT STATUS

getpriority: the nice value, -20..19; as that may be -1, a caller sets
`errno` to 0 first and looks at it after a -1. setpriority: 0. nice:
the new value (again possibly -1). -1 and `errno` on failure.

The system call under getpriority returns 20 minus the value, 1..40,
since a negative result would read as an error; libc turns it back.

### Errors

- **ESRCH**: no process matches *which* and *who*.
- **EINVAL**: *which* is none of the three.
- **EPERM**: setpriority: a process is not the caller's. nice: the
  caller is not root and *inc* is negative.
- **EACCES**: setpriority: a user would lower a value.

## STANDARDS

POSIX.1 (getpriority and setpriority in XSI), with Linux's rule for
who may change a value and its EACCES for lowering one. The effect on
the scheduler is trinix's own and coarse: no process ever waits for
more than d/2 ticks, and nice values do not change a process's place
in the order, only how often it is passed over.

## SEE ALSO

nice(1), renice(8), sched_yield(2), fork(2), top(1)
