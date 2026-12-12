# SCHED_YIELD(2)

## NAME

sched_yield - let other threads run

## SYNOPSIS

    #include <sched.h>

    int sched_yield(void);           /* the call, 96 */

## DESCRIPTION

**sched_yield** gives up the hart: the calling thread goes behind the
other runnable threads, and the next one in the scheduler's round-robin
order runs first. When no other thread is ready to run, the caller
goes on at once.

## EXIT STATUS

0. sched_yield does not fail.

## STANDARDS

POSIX.1. trinix's scheduler is round robin, with no scheduling
policies; nice values give a process fewer turns while others want to
run (getpriority(2)). There is no sched_setscheduler,
sched_setparam or sched_get_priority_max, and posix_spawn(3)'s
scheduling attributes have no effect.

## SEE ALSO

futex(2), thread_create(2), msleep(2), getpriority(2), nice(1)
