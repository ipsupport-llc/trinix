# MMAP(2)

## NAME

mmap, munmap, mprotect, msync - map memory and files into the address space

## SYNOPSIS

    #include <sys/mman.h>

    void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
    int munmap(void *addr, size_t len);
    int mprotect(void *addr, size_t len, int prot);
    int msync(void *addr, size_t len, int flags);

    PROT_NONE 0  PROT_READ 1  PROT_WRITE 2  PROT_EXEC 4
    MAP_SHARED 1  MAP_PRIVATE 2  MAP_FIXED 16  MAP_ANONYMOUS (MAP_ANON) 32

    long _mmap(long *args);     /* the call, 90: addr, len, prot, flags, fd, off */

## DESCRIPTION

A mapping is a range of whole pages in the gap between the heap and
the stack. A page is 2187 trytes on trivm and 4096 bytes on riscv64
(`sysconf(_SC_PAGESIZE)`); *len* is in the same units and is rounded
up to whole pages.

**mmap** makes a mapping of *len* and returns its address. *flags*
holds exactly one of MAP_SHARED and MAP_PRIVATE, and may add
MAP_ANONYMOUS and MAP_FIXED.

- **MAP_ANONYMOUS**: memory that is not a file; *fd* and *off* are not
  used. A page gets a frame, filled with zeros, when it is first
  touched. A mapping of /dev/zero is the same.
- **A file**, open on *fd* for reading, from the page-aligned offset
  *off*. MAP_PRIVATE reads the file's pages into the mapping when mmap
  is called (pages past the end of the file are zero); writes stay in
  the process. MAP_SHARED maps one set of pages that every mapping of
  the file shares, in every process; it is read in from the file's
  first page when the first mapping is made, and written back to the
  file, up to the file's size, when the last mapping of it goes away.
  Meanwhile it is not coherent with read(2) and write(2) of the file.
  At most 32 files are mapped MAP_SHARED at a time, system-wide.
- **MAP_SHARED** memory is shared with the process's threads and, after
  fork(2), with its children. A MAP_PRIVATE mapping is copied for the
  child, as the rest of the process's data is.
- **MAP_FIXED**: the mapping goes at *addr*, which must be page aligned
  and lie in the gap, from a page above the heap's break to the
  stack's limit; what was mapped there is removed first. Without
  MAP_FIXED, *addr* is not used: the mapping goes in the highest free
  range below the stack's limit.

*prot* sets what the pages allow. PROT_WRITE maps them for reading and
writing; PROT_READ or PROT_EXEC alone maps them read-only; PROT_NONE
makes any access fault but keeps the contents. A store to a page that
does not allow it, or a touch of a PROT_NONE page, ends the process
with SIGSEGV and a fault message on the console, as an access outside
its memory does; no handler runs. A file
mapped MAP_SHARED with PROT_WRITE must be open for reading and
writing.

**munmap** removes every page of a mapping in the range *addr* to
*addr* + *len*, splitting a mapping at the boundaries. A range with
nothing mapped in it is not an error.

**mprotect** sets *prot* on the pages from *addr* for *len*, every one
of which must be mapped; it splits mappings at the boundaries. On a
MAP_SHARED file mapping, PROT_WRITE needs the file to have been open
for writing, and makes the file's pages go back to it when the last
mapping goes, as a mapping made with PROT_WRITE does.

**msync** checks its *flags* (not both MS_SYNC and MS_ASYNC) and does
nothing else: the pages of a shared file go back to it when its last
mapping is removed.

A process has at most 64 mappings. They are removed by execve(2) and
when the process ends. The heap cannot grow into a mapping: sbrk(2)
stops a page below the lowest one.

The kernel's call for mmap (90) takes its six arguments as the words
of an array, as socketcall does; munmap is 91 and mprotect 92.

## EXIT STATUS

mmap returns the address of the mapping, or MAP_FAILED (-1) and
`errno`; munmap, mprotect and msync return 0, or -1 and `errno`.

### Errors

- **EINVAL**: *len* is 0 or less; not exactly one of MAP_SHARED and
  MAP_PRIVATE; *prot* outside 0 to 7; *off* or a MAP_FIXED *addr* not
  page aligned, or that *addr* not in the gap; for munmap and
  mprotect, *addr* not page aligned or outside the gap; for msync,
  MS_SYNC with MS_ASYNC.
- **EBADF**: *fd* is not open (without MAP_ANONYMOUS).
- **ENODEV**: *fd* is a pipe, a socket, a device other than /dev/zero,
  a directory or a file of /proc.
- **EACCES**: the file is not open for reading, or PROT_WRITE on a
  MAP_SHARED mapping of a file that is not open for writing.
- **ENOMEM**: no free range is large enough, the process has 64
  mappings, no memory is left (also: a MAP_SHARED file's pages up to
  *off* + *len* outnumber all of memory, since they are all held), or
  (mprotect) a page of the range is not mapped.
- **EFAULT**: (the call 90) the argument array is not readable.

## EXAMPLES

    long pg = sysconf(_SC_PAGESIZE);
    int *n = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (fork() == 0) { *n = 42; _exit(0); }
    wait(0);                                 /* *n is 42 here */

## STANDARDS

POSIX.1, with these differences:

- PROT_EXEC is not enforced: trivm's page tables have no execute bit
  and riscv64's user pages are all executable, so any readable page
  may be run. PROT_WRITE implies PROT_READ.
- A MAP_SHARED file is read in, from its first page to the end of
  the mapping, when it is mapped, and written back only when its last
  mapping goes; read(2) and write(2)
  of the file in between do not see the mapping, nor it them. msync
  does not write anything, and MS_INVALIDATE does nothing.
- MAP_PRIVATE copies the file at mmap time, so later changes to the
  file do not show in the mapping even where the process has not
  written.
- A hint *addr* without MAP_FIXED is ignored, and MAP_FIXED outside the
  gap between heap and stack is EINVAL.
- There is no copy-on-write: fork copies a private mapping's touched
  pages.
- No mlock, madvise, posix_madvise, shm_open or MAP_NORESERVE.

## SEE ALSO

sbrk(2), fork(2), execve(2), open(2), sem_open(3), futex(2), intro(2)
