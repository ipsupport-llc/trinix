# SETSID(2)

## NAME

setsid, getsid - sessions

## SYNOPSIS

    #include <unistd.h>

    int setsid(void);
    int getsid(int pid);

## DESCRIPTION

A session is a set of process groups that share a controlling
terminal. Every process starts in session 0 with the console as its
controlling terminal, and a child is in its parent's session.

**setsid** makes the caller the leader of a new session, whose id is
the caller's pid, and of a new process group with the same id. The
caller loses its controlling terminal. A session leader without a
terminal gets one when it opens a pty slave without `O_NOCTTY`, or with
the TIOCSCTTY request of ioctl(2). When a leader whose terminal is a
pty exits, the terminal's foreground group gets SIGHUP and the
terminal is free again.

**getsid** returns the session id of the process *pid*, 0 meaning the
caller.

## EXIT STATUS

setsid returns the new session id; getsid the session id. On failure
-1 and `errno`.

### Errors

- **EPERM**: (setsid) the caller is a process group leader, or some
  process is in a group whose id is the caller's pid.
- **ESRCH**: (getsid) no such process.

## STANDARDS

POSIX.1. getsid tells any process's session, not only one in the
caller's session.

## SEE ALSO

setpgid(2), tcsetpgrp(2), ioctl(2), open(2), pty(4), tty(4)
