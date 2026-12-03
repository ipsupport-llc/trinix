/* mman.c - <sys/mman.h> over the kernel's mmap (os/kernel/mmap.c). */
#include <sys/mman.h>
#include <errno.h>

long _mmap(long *args);

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    long a[6];
    a[0] = (long)addr;
    a[1] = (long)len;
    a[2] = prot;
    a[3] = flags;
    a[4] = fd;
    a[5] = off;
    long r = _mmap(a);
    return r < 0 ? MAP_FAILED : (void *)r;
}

/* the kernel writes a shared file's pages back when the last mapping
 * of it goes; msync only checks what it is given */
int msync(void *addr, size_t len, int flags)
{
    if ((flags & MS_SYNC) && (flags & MS_ASYNC)) { errno = EINVAL; return -1; }
    (void)addr;
    (void)len;
    return 0;
}
