# INTRO(3)

## NAME

intro - the C library

## SYNOPSIS

    cc prog.c -o prog          (libc is linked by default)

## DESCRIPTION

trinix's libc is its own, written for the system (in /usr/src/lib):
the standard C library, the POSIX calls programs use, and what trinix
adds. It is one archive, /usr/lib/libc.a, linked statically into every
program with /usr/lib/crt0.o; there are no shared libraries. The
headers are in /usr/include.

It has, by header: the standard C ones (<stdio.h>, including
fgetpos(3) and fsetpos(3), <stdlib.h>,
<string.h>, <ctype.h>, <math.h>, <time.h>, <setjmp.h>, <signal.h>,
<locale.h> with the C locale only...), and <unistd.h>, <fcntl.h>,
<dirent.h>, <sys/stat.h>, <sys/wait.h>, <termios.h>, <poll.h>,
<sys/socket.h> and <netdb.h> (IPv4), <pthread.h>, <regex.h>,
<glob.h>, <fnmatch.h>, <pwd.h>, <grp.h>, <shadow.h>, <syslog.h>,
<libgen.h>, <search.h>, <pty.h>, <sys/resource.h>, <sys/statvfs.h>,
<sys/mman.h>, <sys/time.h>, <sched.h>, <spawn.h>, <ftw.h>,
<wordexp.h>, <semaphore.h>, <utmpx.h> (the login records,
utmpx(5)) and <wctype.h> (the case of code points). The system calls are in section 2.

POSIX functions with a page in this section:

| page | what |
|---|---|
| posix_spawn(3) | start a program in a new process, with file actions and attributes |
| nftw(3) | walk a file tree (and ftw) |
| wordexp(3) | expand words as the shell does |
| sem_init(3) | counting semaphores: sem_wait, sem_post and the rest |
| sem_open(3) | named semaphores |
| towlower(3) | the case of a code point, every script Unicode gives case (and towupper) |

What trinix adds, in this section:

| page | what |
|---|---|
| tbytes(3) | the byte view of files of trytes |
| tern(3) | the ternary operations under portable names |
| tnn(3) | ternary neural networks, and TriLM language models |
| crypt(3) | SHA-512-crypt password hashes |
| termcap(3) | terminal capabilities |

and in headers without a page: <trinix.h> (procinfo, the loadable
modules' calls), <tryton.h> (the runtime of Tryton programs, ty(1)).

## STANDARDS

The data model is the machine's: on trivm a char is a tryte and int,
long and pointers are 27-trit words (ternary(7)); on riscv64 it is
LP64 with 8-bit chars. There is one locale, "C" (setlocale accepts ""
and "POSIX" as its names). Most other functions behave as POSIX says;
where one does not, its header's comment says how.

## SEE ALSO

intro(2), cc(1), ternary(7), posix_spawn(3), sem_init(3), tbytes(3), tern(3), tnn(3), towlower(3)
