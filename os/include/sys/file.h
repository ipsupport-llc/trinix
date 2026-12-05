#ifndef _SYS_FILE_H
#define _SYS_FILE_H
/* flock(): a shared or exclusive lock on a whole file, held by the open
 * file (dup and fork share it) until LOCK_UN or its last close; LOCK_NB
 * fails with EWOULDBLOCK instead of waiting (docs/OS.md "flock") */
#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8
int flock(int fd, int op);
#endif
