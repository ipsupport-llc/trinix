# SBRK(2)

## NAME

sbrk - grow or shrink the heap

## SYNOPSIS

    #include <unistd.h>

    void *sbrk(long n);

## DESCRIPTION

A process's heap runs from the end of its data up to the break. **sbrk**
moves the break by *n* units (trytes on trivm, bytes on riscv64):
up for a positive *n*, down for a negative one. `sbrk(0)` reads the
break.

New pages are zeroed. Pages below a lowered break are given back; on a
threaded process the other harts are told to forget them before the
frames are reused. The break may not go below where the heap starts,
nor closer than a page to the lowest page of the stack.

libc's malloc gets its memory with **sbrk** and never gives it back; so
do the thread stacks of libc's pthreads (see guard(2)). A program that
uses malloc should leave the break alone.

## EXIT STATUS

The old break; `(void *)-1` and `errno` on failure.

### Errors

- **ENOMEM**: the new break would leave the heap's range, or there are
  no free frames.

## STANDARDS

sbrk is in no current POSIX; this one is the classic call, with *n* a
long. There is no brk.

## SEE ALSO

guard(2), fork(2), execve(2), thread_create(2)
