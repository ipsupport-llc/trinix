# UPTIME(1)

## NAME

uptime - show how long the system has been running

## SYNOPSIS

    uptime

## DESCRIPTION

**uptime** prints one line: the time of day, how long it is since the
system started, the number of processes and the three load averages:

     19:31:02 up 2:05, 4 processes, load average: 0.15, 0.03, 0.01

The time since boot comes from the uptime(2) system call and is shown
as seconds (`42 s`), minutes (`17 min`), hours and minutes (`2:05`),
or days, hours and minutes (`3 days, 4:10`).

The process count and the load averages come from /proc/loadavg. A
load average is the number of processes ready to run (running, or
waiting for a hart), averaged over 1, 5 and 15 minutes; the kernel
updates them every 5 seconds. When /proc/loadavg cannot be read they
are shown as `?`.

Arguments are ignored.

## EXIT STATUS

0.

## FILES

- `/proc/loadavg`: the three load averages, then `RUNNING/TOTAL`.

## STANDARDS

Not in POSIX. The line has the shape of the BSDs' and Linux's; there
are no options.

## SEE ALSO

top(1), ps(1), nproc(1), uptime(2)
