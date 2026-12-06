# SEM_OPEN(3)

## NAME

sem_open, sem_close, sem_unlink - named semaphores

## SYNOPSIS

    #include <semaphore.h>
    #include <fcntl.h>

    sem_t *sem_open(const char *name, int oflag, ...);   /* with O_CREAT: mode_t mode, unsigned value */
    int sem_close(sem_t *s);
    int sem_unlink(const char *name);

## DESCRIPTION

A named semaphore is a semaphore (sem_init(3)) that processes find by
its name, which starts with `/` and has no other: `/jobs`. It is the
file `/tmp/sem.NAME` (NAME without the `/`), which every process that
opens it maps MAP_SHARED (mmap(2)); sem_wait, sem_post and the rest
work on it as on any semaphore.

**sem_open** opens the semaphore *name* and returns its address. With
O_CREAT in *oflag* it takes two more arguments, a file mode (as for
open(2), less the umask) and the starting count, and makes the
semaphore if it does not exist; with O_EXCL as well it fails if it
does. The new file is written whole in a directory of its own,
`/tmp/.semXXXXXXXXXX` (ten random letters and digits, made by mkdir(2)
with mode 0700, which fails on any name that exists), and then linked
to its name, so no other process ever opens it half made, and no one
can plant a file or a symbolic link where it is written. Without
O_CREAT the semaphore must exist.
Each process needs read and write permission on the file.

**sem_close** unmaps the semaphore from the calling process.
**sem_unlink** removes its name: processes that have it open keep it,
and a sem_open of the name after that makes a new one.

The count lives in the shared pages of the file, which go back to the
file when the last process unmaps it; the semaphore lasts until
sem_unlink, and a reboot keeps the count the last close left, as long
as /tmp is kept.

## EXIT STATUS

sem_open returns the semaphore's address, or SEM_FAILED (a null
pointer) and `errno`; sem_close and sem_unlink return 0, or -1 and
`errno`.

### Errors

- **EINVAL**: *name* does not start with `/`, is only `/`, or has
  another `/`; the starting count is above SEM_VALUE_MAX.
- **ENAMETOOLONG**: *name* is too long. A file name has at most 255
  characters (TFS), and `sem.NAME` must fit in it: NAME has at most
  251.
- **EEXIST**: O_CREAT and O_EXCL, and the semaphore exists.
- **ENOENT**: the semaphore does not exist (sem_open without O_CREAT,
  sem_unlink).
- **EACCES**: the file's mode does not let the caller read and write it.
- **ENOMEM**: from mmap(2), among other cases when 32 files are mapped
  MAP_SHARED in the whole system already.

## EXAMPLES

    sem_t *s = sem_open("/lock", O_CREAT, 0600, 1);
    sem_wait(s);
    /* one process at a time */
    sem_post(s);
    sem_close(s);

## STANDARDS

POSIX.1, with these differences. Opening the same name twice in a
process maps it twice, at two addresses, where POSIX gives the same
address back; both work. The names are files in /tmp, which anyone
can list, and each open semaphore takes one of the 32 slots the
kernel has for files mapped MAP_SHARED. A count may survive a reboot.

## SEE ALSO

sem_init(3), mmap(2), open(2), futex(2)
