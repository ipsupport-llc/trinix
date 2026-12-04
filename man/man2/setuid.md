# SETUID(2)

## NAME

setuid, setgid - set the user or group id

## SYNOPSIS

    #include <unistd.h>

    int setuid(int uid);
    int setgid(int gid);

## DESCRIPTION

**setuid** sets the user ids. If the effective uid is 0, the real,
effective and saved uids all become *uid*: root gives up root for good
(login and su do this). Otherwise only the effective uid changes, and
only to the real or the saved uid.

**setgid** does the same for the group ids. Whether the caller may set
all three is decided by its effective uid being 0, as for setuid.

The ids belong to the process: a change in one thread is copied to
the others.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller is not root and the id is neither its real nor
  its saved one.

## STANDARDS

POSIX.1, with root defined as effective uid 0.

## SEE ALSO

getuid(2), setresuid(2), execve(2), chmod(2), passwd(5)
