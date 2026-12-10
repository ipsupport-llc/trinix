# TCSETPGRP(2)

## NAME

tcsetpgrp, tcgetpgrp - a terminal's foreground process group

## SYNOPSIS

    #include <unistd.h>

    int tcsetpgrp(int fd, int pgid);
    int tcgetpgrp(int fd);

## DESCRIPTION

Each terminal has a foreground process group. The characters that
raise signals (^C for SIGINT, ^\\ for SIGQUIT, ^Z for SIGTSTP) send
them to that group, and SIGWINCH goes there when the window size
changes. The other groups of the session are in the background: one
that reads the terminal is stopped with SIGTTIN (tty(4)).

**tcsetpgrp** makes *pgid* the foreground group of the terminal open
on *fd*, which must be the caller's controlling terminal; *pgid* must
be a group with a member in the caller's session. A caller in a
background group gets SIGTTOU for its group, which stops it, unless it
ignores or blocks SIGTTOU: then the call goes on. TIOCSPGRP of
ioctl(2) is the same call.

**tcgetpgrp** returns the foreground group of the terminal on *fd*; it
is the TIOCGPGRP request of ioctl(2).

The kernel's call (25) takes its arguments the other way round:
`tcsetpgrp(pgid, fd)`; libc swaps them.

## EXIT STATUS

tcsetpgrp returns 0, tcgetpgrp the group id; -1 and `errno` on
failure.

### Errors

- **EBADF**: *fd* is not open.
- **ENOTTY**: *fd* is not a terminal, or not the caller's controlling
  terminal (for tcsetpgrp).
- **EINVAL**: *pgid* is 0 or less.
- **EPERM**: no process of the caller's session is in the group *pgid*.
- **EIO**: the caller is in a background group that is orphaned
  (setpgid(2)).
- **EINTR**: the caller is in a background group and catches SIGTTOU.

## STANDARDS

POSIX.1. The SIGTTOU check does not apply to init's children (process
group 1), nor to a caller in an orphaned group while the terminal's
foreground group has no members left (after the shell that set it has
gone); a group that is not orphaned gets SIGTTOU even then.

## SEE ALSO

setpgid(2), setsid(2), ioctl(2), tty(4), console(4), sh(1)
