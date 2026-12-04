# TTY(1)

## NAME

tty - print the name of the terminal

## SYNOPSIS

    tty

## DESCRIPTION

**tty** prints the path of the terminal its standard input is open on,
such as `/dev/console` or `/dev/pts/0`, or `not a tty` when the
standard input is not a terminal.

## EXIT STATUS

0 when the standard input is a terminal, 1 when it is not, 2 on an
error (a wrong argument, a failed write).

## EXAMPLES

    tty
    if tty > /dev/null; then echo interactive; fi

## STANDARDS

POSIX tty, without the obsolete -s option (use the exit status, as
above). trinix looks for the terminal's device in /dev/pts, then in
/dev.

## SEE ALSO

console(4), pty(4), tty(4), ssh(1)
