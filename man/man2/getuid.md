# GETUID(2)

## NAME

getuid, geteuid, getgid, getegid - user and group ids

## SYNOPSIS

    #include <unistd.h>

    int getuid(void);
    int geteuid(void);
    int getgid(void);
    int getegid(void);

## DESCRIPTION

A process has three user ids and three group ids:

- the real ids: who started it;
- the effective ids: whom the kernel checks permissions for;
- the saved ids: what execve(2) set the effective ids to, so a setuid
  program can switch back to them.

**getuid** and **getgid** return the real ids, **geteuid** and
**getegid** the effective ones. They differ after execve(2) of a
setuid or setgid file. The saved ids have no call to read them.

Root is the effective uid 0: it passes every permission check, except
that it still needs some x bit to execute a file. Group permission is
checked with the effective gid alone; there are no supplementary
groups in the kernel. libc's getgroups reads /etc/group instead.

The ids are per process: all threads share them.

## EXIT STATUS

The id. These calls do not fail.

## STANDARDS

POSIX.1. ids are words on trivm. Supplementary groups are not part of
the kernel's checks.

## SEE ALSO

setuid(2), setresuid(2), access(2), chown(2), passwd(5), group(5)
