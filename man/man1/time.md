# TIME(1)

## NAME

time - run a command and report the time it took

## SYNOPSIS

    time [-p] COMMAND [ARG...]

## DESCRIPTION

**time** runs COMMAND with its ARGs, waits for it to end and then
writes to the standard error the time that passed and the processor
time it used, in seconds:

    real 2.130000
    user 0.000000
    sys 0.000000

`real` is the time on the clock from start to end, `user` and `sys`
the processor time COMMAND and the children it waited for spent in
their own code and in the system. When COMMAND was killed by a
signal, **time** first writes `Command terminated by signal N`.

On trinix only `real` is measured: the system does not yet report the
processor time of children, so `user` and `sys` are always 0. The
clock counts in hundredths of a second. top(1) and ps(1) show the
processor time of running processes.

## OPTIONS

- **-p**: accepted; the output is always in the form above.

## EXIT STATUS

The exit status of COMMAND; 128 plus the signal number when a signal
killed it; 127 when COMMAND was not found, 126 when it could not be
run.

## EXAMPLES

    time make
    time sh -c 'sort big > /dev/null'

## STANDARDS

POSIX time, whose -p output form this is (with six decimals). On
trinix user and sys are always 0, as described above.

## SEE ALSO

sh(1), top(1), ps(1), uptime(1)
