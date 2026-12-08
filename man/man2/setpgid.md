# SETPGID(2)

## NAME

setpgid, getpgid, getpgrp - process groups

## SYNOPSIS

    #include <unistd.h>

    int setpgid(int pid, int pgid);
    int getpgid(int pid);
    int getpgrp(void);

## DESCRIPTION

A process group is a set of processes that a terminal or kill(2) can
signal together. A new process is in its parent's group.

**setpgid** puts the process *pid* in the group *pgid*. A *pid* of 0
means the caller; otherwise it must be a child of the caller, in the
caller's session. A *pgid* of 0 means the group whose id is the
process's own pid, which makes it a group leader; any other *pgid*
must be a group that exists in the caller's session (another process
is in it, a zombie too). A session leader cannot move. The change is
copied to every thread of the process.

**getpgid** returns the group of the process *pid*, 0 meaning the
caller. **getpgrp** is `getpgid(0)`.

### Job control

A shell with job control (sh(1)) puts each job in a group of its own
and makes the group of the job in the foreground the terminal's
(tcsetpgrp(2)). ^Z on the terminal stops that group (SIGTSTP), and a
group in the background that reads the terminal is stopped with
SIGTTIN (tty(4)); waitpid(2) can wait for a group's members.

A group is *orphaned* when none of its members has a parent in another
group of the same session; init does not count as such a parent.
SIGTSTP, SIGTTIN and SIGTTOU do not stop the members of an orphaned
group, since no shell is left to continue them, and such a group
reading the terminal from the background gets EIO. When a process
ends and that leaves a group orphaned (its own, or one of its
children's) with a stopped member, every member of the group gets
SIGHUP and then SIGCONT, so the stopped ones do not wait forever.

## EXIT STATUS

setpgid returns 0; getpgid and getpgrp return the group id. On failure
-1 and `errno`.

### Errors

- **ESRCH**: (setpgid) *pid* is not the caller or one of its children;
  (getpgid) no such process.
- **EPERM**: (setpgid) *pid* is in another session or leads its
  session, or *pgid* is no group of the caller's session.
- **EINVAL**: (setpgid) a negative *pgid*.

## STANDARDS

POSIX.1, but a child that has already run execve(2) may still be
moved (POSIX: EACCES).

## SEE ALSO

setsid(2), tcsetpgrp(2), kill(2), waitpid(2), getpid(2), tty(4), sh(1)
