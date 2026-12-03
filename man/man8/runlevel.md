# RUNLEVEL(8)

## NAME

runlevel - print the current runlevel

## SYNOPSIS

    runlevel

## DESCRIPTION

**runlevel** prints the runlevel init(8) is in, as `N` and the level
(`N 3`): 1 for single-user, 3 for multi-user. The `N` stands where
other systems print the level before the last change, which trinix
does not keep.

init writes the level to the sysctl `kernel.runlevel` each time it
enters one; runlevel reads it from /proc/sys/kernel/runlevel.

## EXIT STATUS

0, or 1 when the level cannot be read (it prints `runlevel: unknown`).

## FILES

- `/proc/sys/kernel/runlevel`: the level.

## EXAMPLES

    runlevel
    sysctl -n kernel.runlevel      # the same, the level alone

## STANDARDS

Not in POSIX. trinix's runlevel takes no arguments and keeps no
history of levels.

## SEE ALSO

init(8), shutdown(8), sysctl(8), rc(8)
