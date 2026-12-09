# KILL(1)

## NAME

kill - send a signal to processes

## SYNOPSIS

    kill [-s NAME | -NAME | -NUMBER] PID...
    kill -l [STATUS]

## DESCRIPTION

**kill** sends a signal, TERM unless told otherwise, to each process
PID. A PID of 0 or below is passed to kill(2) as it is, which gives it
its meaning; write `--` before it so that it is not taken for a
signal (`kill -- -1`). Signal 0 sends nothing and only tests whether
the process exists and may be signalled.

Signal names are written without `SIG`, in either case: `HUP`, `int`.
kill knows 0, ABRT, ALRM, BUS, CHLD, CONT, FPE, HUP, ILL, INT, KILL,
PIPE, QUIT, SEGV, STOP, TERM, TRAP, TSTP, TTIN, TTOU, URG, USR1 and
USR2.

## OPTIONS

- **-s** *NAME*: send the signal NAME.
- **-***NAME*, **-***NUMBER*: send the signal NAME, or the signal of
  that number.
- **-l**: list the signal names. **-l** *STATUS*: print the name of
  the signal of that number; a STATUS above 128, the exit status of a
  process a signal killed, is taken as 128 plus the signal.

## EXIT STATUS

0 when every signal was sent, 1 when one could not be, or for a wrong
signal or command line.

## EXAMPLES

    kill 1234                # TERM
    kill -9 1234             # KILL, which cannot be caught
    kill -s HUP 1234
    kill -l 137              # KILL

## STANDARDS

POSIX kill. Only the signals of the list can be sent, by name or by
number: trinix's others, such as WINCH, cannot be sent with kill.

## SEE ALSO

ps(1), top(1), kill(2), sigaction(2)
