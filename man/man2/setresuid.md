# SETRESUID(2)

## NAME

setresuid, setresgid, seteuid, setegid, setreuid, setregid - set real, effective and saved ids

## SYNOPSIS

    #include <unistd.h>

    int setresuid(long r, long e, long s);
    int setresgid(long r, long e, long s);
    int seteuid(int uid);
    int setegid(int gid);
    int setreuid(int r, int e);
    int setregid(int r, int e);

## DESCRIPTION

**setresuid** sets the real, effective and saved user ids to *r*, *e*
and *s*; -1 leaves that one as it is. Root (effective uid 0) may set
any values. Any other process may set each of them only to one of its
current real, effective or saved uids, so a setuid program can trade
its ids back and forth but cannot take a new one.

**setresgid** does the same for the group ids; the right to set any
value again comes from an effective uid of 0.

The others are libc over these: **seteuid**(e) is setresuid(-1, e,
-1), **setreuid**(r, e) is setresuid(r, e, -1), and the same for the
gid versions.

The ids belong to the process: a change in one thread is copied to
the others.

## EXIT STATUS

0; -1 and `errno` on failure. On failure nothing is changed.

### Errors

- **EPERM**: the caller is not root and asks for an id that is none of
  its real, effective and saved ones.

## STANDARDS

setresuid and setresgid are as on Linux and the BSDs; seteuid, setegid,
setreuid and setregid are POSIX.1. setreuid and setregid leave the
saved id as it is, even when the real one changes. setgroups succeeds for
root and does nothing, and initgroups does nothing: the kernel checks
the effective gid alone.

## SEE ALSO

setuid(2), getuid(2), execve(2), access(2)
