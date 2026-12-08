# SYNC(2)

## NAME

sync - put every write on the host's disk

## SYNOPSIS

    #include <unistd.h>

    void sync(void);

## DESCRIPTION

**sync** makes the emulator write the disk image, with every write the
system has made to it, to the host's disk, and returns when that is
done. The kernel's cache writes through, so the writes are all in the
image already; what sync adds is the host's own flush (fsync on the
host; FlushFileBuffers on Windows).

The emulator does the same by itself when the system powers off or
reboots and when it exits with a disk. On an emulator older than the
disk's flush command, sync returns at once.

## EXIT STATUS

None.

## STANDARDS

POSIX.1, where sync may return before the writes are done; trinix's
returns after. It is system call 82 with descriptor -1 (docs/OS.md
"sync"), the call fsync(2) uses.

## SEE ALSO

fsync(2), sync(1), shutdown(8)
