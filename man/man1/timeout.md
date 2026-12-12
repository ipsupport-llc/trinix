# TIMEOUT(1)

## NAME

timeout - run a command with a time limit

## SYNOPSIS

    timeout [-s SIG] [-k KILLAFTER] DURATION CMD [ARG...]

## DESCRIPTION

**timeout** starts CMD with its arguments in a separate process group.
If it is still running after DURATION, timeout sends SIGTERM to the
command and its process group. A duration of zero disables the limit.
Without a timeout, the command's exit status is returned. HUP, INT,
QUIT and TERM received by timeout are forwarded to the command group.

Durations are nonnegative decimal numbers in seconds, optionally
followed by s (seconds), m (minutes) or h (hours). The timer has
millisecond resolution and the kernel rounds to clock ticks.
Out-of-range durations are refused.

## OPTIONS

- **-s** *SIG*: send this signal instead of TERM. Accepts a signal
  number or an uppercase name, with or without the SIG prefix.
- **-k** *KILLAFTER*: after sending the timeout signal, allow this
  additional duration before sending KILL. Zero disables escalation.
- **--**: end options.

## EXIT STATUS

- 124: the time limit expired.
- 125: invalid arguments or an internal failure.
- 126: CMD was found but could not be executed.
- 127: CMD was not found.
- 137: the timed-out command was killed with KILL, including escalation.
- Otherwise, CMD's exit status, or 128 plus its terminating signal.

## EXAMPLES

    timeout 30 make check
    timeout -k 2s 1m sh task.sh
    timeout -s INT 10 command

## STANDARDS

The timeout utility is specified by POSIX.1-2024. This implementation
supports the synopsis above and GNU-style timeout exit statuses. It
omits GNU long options, --foreground, --preserve-status and --verbose,
and the d duration suffix. The command runs in its own process group.
When standard input is the foreground controlling terminal, timeout
hands it to the command group and restores it on exit.

## SEE ALSO

kill(1), sleep(1), sh(1)
