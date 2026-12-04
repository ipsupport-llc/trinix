#ifndef _SYS_MMAN_H
#define _SYS_MMAN_H
/* <sys/mman.h> - memory mappings (docs/OS.md "Memory mappings").
 *
 * Mappings lie in the hole between the heap and the stack, placed from
 * the top down. Lengths are in the machine's units (trytes on trivm,
 * bytes on riscv64) and rounded up to whole pages (sysconf(_SC_PAGESIZE):
 * 2187 or 4096); addresses and file offsets must be page aligned.
 * - MAP_ANONYMOUS pages are zero and get a frame when first touched.
 * - MAP_PRIVATE of a file copies the file's pages in at mmap time
 *   (past its end: zero); writes stay in the process.
 * - MAP_SHARED is shared with the process's threads and, across fork,
 *   with the children. A file mapped MAP_SHARED has one set of pages
 *   for every process that maps it; PROT_WRITE needs the file open for
 *   writing, and what was written goes back to the file (up to its
 *   size) when the last mapping of it is gone. It is not coherent with
 *   read() and write() of the file meanwhile.
 * - PROT_NONE keeps the contents; PROT_WRITE implies PROT_READ, and
 *   PROT_EXEC is not enforced (any readable page may be run).
 * - mprotect applies to mapped pages only (ENOMEM otherwise); munmap of
 *   a range with nothing mapped succeeds. At most 64 mappings a process.
 * - MAP_FIXED takes an address in the hole (EINVAL elsewhere) and
 *   replaces what was mapped there; without it the address is a hint
 *   that is not used.
 */
#include <sys/types.h>
#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_FIXED     16
#define MAP_ANONYMOUS 32
#define MAP_ANON      MAP_ANONYMOUS
#define MAP_FAILED ((void *)-1)
#define MS_ASYNC      1
#define MS_INVALIDATE 2
#define MS_SYNC       4
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int munmap(void *addr, size_t len);
int mprotect(void *addr, size_t len, int prot);
int msync(void *addr, size_t len, int flags);   /* checks its arguments; the write-back is at the last unmap */
#endif
