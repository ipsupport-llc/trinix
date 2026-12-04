# INTRO(2)

## NAME

intro - the system calls of trinix

## SYNOPSIS

    #include <unistd.h>
    #include <errno.h>

    TRAP n     trivm: arguments in r1..r4, the result in r1
    ECALL      riscv64: the number in a7, arguments in a0..a3, the result in a0

## DESCRIPTION

Section 2 of the manual describes the calls into the trinix kernel and
the C library functions that make them.

A program makes a call with one instruction. On trivm it is `TRAP n`,
the call's number n in the instruction itself, with up to four
arguments in r1 to r4; the kernel puts its result in r1. On riscv64 it
is `ECALL` with the number in a7 and the arguments in a0 to a3, where
the psABI passes them; the result comes back in a0. The numbers are
the same on both machines.

A result of 0 or more is the call's answer. A negative result is the
negated error number: -2 is ENOENT. The C library's stub for each call
turns a negative result into -1 and stores the error in `errno`, which
is kept per thread. `_futex` is the exception: it hands back -errno as
it is. A call that does not return (`_exit`, `execve` when it
succeeds, `sigreturn`) has no result. A number the kernel does not know
gives ENOSYS.

A call that has to wait (a read of an empty pipe, wait, poll, a socket
that is not ready) does not sleep half done inside the kernel. It
sleeps before it has changed anything, with the program counter put
back on the TRAP, and when it is woken it runs again from the start.
A signal handler that comes while it waits decides what follows, as
POSIX has it (sigaction(2)): with SA_RESTART (signal(3)'s handlers
have it) the call is made again once the handler returns; without, it
fails with EINTR, having done nothing. poll, msleep, pause and
sigsuspend fail with EINTR either way; execve and futex are always
made again.

Several calls take or give their data in a form of trinix's own, which
libc converts: stat's nine words become `struct stat`, wait's status
becomes the POSIX encoding, and every socket call goes through one
call, socketcall; mmap passes its six arguments in an array. A stub with a leading underscore (`_open`, `_fstat`,
`_waitopt`) is such a case; its page is under the name programs use.

On trivm a char is a tryte (9 trits), and int and long are words of 27
trits; memory and files are addressed in trytes, so every size and
offset a call takes or returns counts trytes there. On riscv64 they
count bytes.

### The calls

| n | call | page | n | call | page |
|---|---|---|---|---|---|
| 1 | _exit | _exit(2) | 39 | poll | poll(2) |
| 2 | fork | fork(2) | 40 | getuid | getuid(2) |
| 3 | read | read(2) | 41 | geteuid | getuid(2) |
| 4 | write | write(2) | 42 | getgid | getuid(2) |
| 5 | open | open(2) | 43 | getegid | getuid(2) |
| 6 | close | close(2) | 44 | setuid | setuid(2) |
| 7 | wait | wait(2) | 45 | setgid | setuid(2) |
| 8 | execve | execve(2) | 46 | chmod | chmod(2) |
| 9 | getpid | getpid(2) | 47 | chown | chown(2) |
| 10 | sbrk | sbrk(2) | 48 | umask | umask(2) |
| 11 | msleep | msleep(2) | 49 | access | access(2) |
| 12 | dup | dup(2) | 50 | ftruncate | truncate(2) |
| 13 | pipe | pipe(2) | 51 | truncate | truncate(2) |
| 14 | chdir | chdir(2) | 52 | utime | utime(2) |
| 15 | mkdir | mkdir(2) | 53 | futimens | utime(2) |
| 16 | unlink | unlink(2) | 54 | fchmod | chmod(2) |
| 17 | fstat | stat(2) | 55 | wait with WNOHANG | wait(2) |
| 18 | kill | kill(2) | 56 | getpgid | setpgid(2) |
| 19 | uptime | uptime(2) | 57 | atbase, for the at-calls | openat(2) |
| 20 | poweroff | poweroff(2) | 58 | klogctl | klogctl(2) |
| 21 | lseek | lseek(2) | 59 | statfs | statfs(2) |
| 22 | getcwd | getcwd(2) | 60 | remount | remount(2) |
| 23 | procinfo | procinfo(2) | 61 | modalloc | modload(2) |
| 24 | setpgid | setpgid(2) | 62 | modload | modload(2) |
| 25 | tcsetpgrp | tcsetpgrp(2) | 63 | modunload | modload(2) |
| 26 | dup2 | dup(2) | 64 | socketcall | socket(2) |
| 27 | getppid | getpid(2) | 65 | fcntl | fcntl(2) |
| 28 | rename | rename(2) | 66 | setsid | setsid(2) |
| 29 | ioctl | ioctl(2) | 67 | getsid | setsid(2) |
| 30 | link | link(2) | 68 | setresuid | setresuid(2) |
| 31 | symlink | symlink(2) | 69 | setresgid | setresuid(2) |
| 32 | readlink | readlink(2) | 70 | corelimit | getrlimit(2) |
| 33 | lstat | stat(2) | 71 | thread_create | thread_create(2) |
| 34 | time | time(2) | 72 | thread_exit | thread_create(2) |
| 35 | sigaction | sigaction(2) | 73 | futex | futex(2) |
| 36 | sigreturn | sigaction(2) | 74 | gettid | getpid(2) |
| 37 | alarm | alarm(2) | 75 | guard | guard(2) |
| 38 | pause | pause(2) | 76 | rlimit | getrlimit(2) |
| 77 | chroot | chroot(2) | 80 | mknod | mknod(2) |
| 78 | getpriority | getpriority(2) | 81 | flock | flock(2) |
| 79 | setpriority | getpriority(2) | 82 | fsync, fdatasync, sync | fsync(2), sync(2) |
| 85 | waitpid | waitpid(2) | 93 | sigmask, sigpending | sigprocmask(2) |
| 90 | mmap | mmap(2) | 94 | sigsuspend | sigsuspend(2) |
| 91 | munmap | mmap(2) | 95 | itimer | setitimer(2) |
| 92 | mprotect | mmap(2) | 96 | sched_yield | sched_yield(2) |

## EXIT STATUS

Each page says what its call returns. Through libc a failed call
returns -1 (or a null pointer, for a function that returns one) and
sets `errno`; the kernel itself returns -errno.

## FILES

- `/usr/share/doc/reference/OS.md`: the kernel's contract, with the
  call numbers.
- `/usr/share/doc/reference/NET.md`: the network and the socket calls.

## STANDARDS

The calls follow POSIX where POSIX has them, with the differences
listed on each page. The numbers, the TRAP convention and the calls
with no POSIX counterpart (msleep, uptime, poweroff, procinfo,
klogctl, remount, the module and thread calls, futex, guard) are
trinix's own.

## SEE ALSO

intro(7), man(7), ternary(7), sh(1), cc(1)
