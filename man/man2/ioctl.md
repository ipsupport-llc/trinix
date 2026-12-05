# IOCTL(2)

## NAME

ioctl - control a device or socket

## SYNOPSIS

    #include <sys/ioctl.h>

    int ioctl(int fd, long req, ...);

## DESCRIPTION

**ioctl** performs the request *req* on the file open on *fd*, with a
pointer as its third argument. The requests have Linux's numbers.

On any file:

- `FIONBIO`: the word at the argument turns non-blocking mode on (not
  0) or off, as `O_NONBLOCK` does.

On a terminal (the console, a pty slave, /dev/tty); see tty(4):

- `TCGETS`: copy the terminal's modes (`struct termios`) out.
- `TCSETS`, `TCSETSW`, `TCSETSF`: set them; TCSETSF also throws away
  input not yet read. Output is never queued, so TCSETSW waits for
  nothing.
- `TIOCGWINSZ`: the window size, `struct winsize` (four words: rows,
  columns, and two pixel sizes that are 0). The console's is the
  screen's.
- `TIOCSWINSZ`: set it, and send SIGWINCH to the foreground group if it
  changed. Not on the console.
- `TIOCSCTTY`: make the terminal the caller's controlling terminal.
  The caller must lead a session without one; a terminal held by
  another session is taken only by root. Not for the console.
- `TIOCNOTTY`: give up the controlling terminal; a session leader also
  frees it for others.
- `TIOCGPGRP`, `TIOCSPGRP`: read or set the foreground process group,
  a word. Setting needs the terminal to be the caller's own.
- `FIONREAD`: the number of units waiting to be read, a word.

On a pty master (pty(4)): `TIOCGPTN` gives the pty's number;
`TIOCSCHARS` with 1 makes the master carry characters as they are, with
0 UTF-8 bytes again (trivm only: on binary machines both are bytes); the
terminal requests act on the slave's settings, except TIOCSCTTY,
TIOCNOTTY and TIOCSPGRP, which give ENOTTY.

On a socket: `FIONBIO`; `SIOCGIFNAME`, `SIOCGIFINDEX`, `SIOCGIFFLAGS`,
`SIOCSIFFLAGS` (root) and the other interface requests of
`<net/if.h>`; the rest go to the socket's family.

libc's tcgetattr, tcsetattr, tcgetpgrp, isatty and openpty are built
on these.

## EXIT STATUS

0 for most requests; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* is not open.
- **ENOTTY**: the file is not a terminal and the request is not one it
  knows, or TIOCNOTTY or TIOCSPGRP on a terminal that is not the
  caller's.
- **EINVAL**: a terminal request it does not know, or TIOCSWINSZ on the
  console.
- **EPERM**: TIOCSCTTY by a process that is not a session leader, that
  has a terminal already, or that is not root and asks for one another
  session holds.
- **ENODEV**: an interface that does not exist.
- **EFAULT**: the argument is outside the process.

## STANDARDS

ioctl is not in POSIX's base; the requests and their numbers are
Linux's. An unknown request on a terminal gives EINVAL, as on older
systems, where Linux gives ENOTTY. There are no line speeds: the
console reports 38400 and accepts any.

## SEE ALSO

tcsetpgrp(2), setsid(2), fcntl(2), open(2), socket(2), tty(4), pty(4), console(4), termcap(3)
