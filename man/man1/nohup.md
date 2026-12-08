# NOHUP(1)

## NAME

nohup - run a command that goes on when the terminal hangs up

## SYNOPSIS

    nohup COMMAND [ARG...]

## DESCRIPTION

**nohup** sets the hangup signal (SIGHUP) to be ignored and runs
COMMAND with its ARGs in its place, so COMMAND is not stopped when its
terminal goes away (a closed ssh(1) session, say).

When the standard output is a terminal, **nohup** sends it to the end
of the file `nohup.out` in the current directory instead, making the
file (readable and writable by its owner alone) when there is none.
When the standard error is a terminal it goes where the standard
output goes.

## EXIT STATUS

The exit status of COMMAND; 127 when COMMAND was not found, or when
**nohup** itself failed (nohup.out could not be opened, say); 126 when
COMMAND was found but could not be run.

## FILES

- `nohup.out`: the output of COMMAND when it would have gone to a
  terminal.

## EXAMPLES

    nohup make > build.log 2>&1 &
    nohup ./server &

## STANDARDS

POSIX nohup, except that when nohup.out cannot be made in the current
directory it is not tried in the home directory: nohup exits 127.

## SEE ALSO

setsid(1), nice(1), sh(1), sigaction(2)
