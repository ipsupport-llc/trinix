# GUARD(2)

## NAME

guard - make a heap page a guard page, or a page again

## SYNOPSIS

    /* no header declares it; libc's pthreads use it */
    long _guard(long va, long on);        /* the call, 75 */

## DESCRIPTION

**guard** works on the page at *va*, which must be page-aligned and
lie inside the heap, below the break (sbrk(2)). With *on* not 0 the
page is unmapped, so any access to it faults and the process gets
SIGSEGV; on a threaded process the other harts are told to forget the
page before its frame is reused. With *on* 0 the page is mapped again,
filled with zeros.

libc puts a guard page at the bottom of each thread's stack, so a
stack that overflows faults instead of running into the memory below.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *va* is not page-aligned, or the page is not entirely
  inside the heap.
- **ENOMEM**: no free frame to map the page again.

## STANDARDS

trinix's own. A page is 2187 trytes on trivm and 4096 bytes on
riscv64.

## SEE ALSO

sbrk(2), thread_create(2), sigaction(2)
