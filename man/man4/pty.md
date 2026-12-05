# PTY(4)

## NAME

pty, pts - pseudo-terminals

## SYNOPSIS

    #include <pty.h>

    int openpty(int *master, int *slave, char *name,
                const struct termios *t, const struct winsize *ws);
    int login_tty(int fd);

    /dev/pty0 ... /dev/pty7       masters (major 6)
    /dev/pts/0 ... /dev/pts/7     slaves (major 7)

## DESCRIPTION

A pseudo-terminal is a pair: the slave is a terminal like the console,
with the same line discipline (tty(4)), and the master is the other
end, held by a program that plays the terminal: dropbear(8) for an ssh
session, screen(1) for a window. What the master writes is the slave's
input (echoed, edited into lines, ^C turned into a signal); what
programs write to the slave, after OPOST and ONLCR, and the echo are
what the master reads.

openpty finds a free pair and opens both ends (and copies the slave's
name to name, and sets its modes and size from t and ws, where they are
not null); opening a master that is in use gives EBUSY. TIOCGPTN on a
master gives its number. login_tty makes fd, a slave, the controlling
terminal of a new session and the standard input, output and error.

- Closing the master hangs the slave up: its reads return 0, its
  writes fail with EIO, and the session's leader and the foreground
  group get SIGHUP. When every file of the slave is closed, the master
  reads 0.
- TIOCSWINSZ on either end sets the window size and sends SIGWINCH to
  the foreground group; the termios requests on the master work on the
  slave's modes.
- On trivm the master reads the slave's characters as UTF-8 bytes and
  takes UTF-8 bytes it writes as characters, for a program whose other
  end wants bytes (sshd, the network). `ioctl(fd, TIOCSCHARS, 1)` on the
  master carries characters as they are instead, for one whose other
  end is a terminal of trinix (screen does it for its windows); 0 goes
  back to bytes. On binary machines text is UTF-8 bytes on both ends,
  and TIOCSCHARS changes nothing.
- A session leader without a terminal that opens a slave (without
  O_NOCTTY) takes it as its controlling terminal.

On trivm the slave carries characters and the master bytes, the slave's
characters in the byte view (tbytes(3)): the master reads the UTF-8 of
each character and what it writes as UTF-8 becomes characters, a
sequence split between two calls kept for the next. So a program on
the master side speaks bytes, as on any other system, and programs on
the slave see characters, as on the console. On riscv64 both ends pass
UTF-8 bytes.

## FILES

- /dev/pty0 to /dev/pty7, /dev/pts/0 to /dev/pts/7

## STANDARDS

POSIX's posix_openpt, grantpt and unlockpt are not there; openpty is
the BSD way. There are eight pairs, so eight terminal sessions at once.

## SEE ALSO

tty(4), console(4), tbytes(3), screen(1), dropbear(8)
