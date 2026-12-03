# _EXIT(2)

## NAME

_exit - end the calling process

## SYNOPSIS

    #include <unistd.h>

    void _exit(int code);

## DESCRIPTION

**_exit** ends the process at once with the status *code*. Every
thread of the process ends with it: the other threads are marked,
woken and leave at their next way through the kernel. When the last
one is gone the process's descriptors are closed (which releases its
record locks), its memory is freed, its children are handed to init
(process 1), and it stays a zombie until its parent collects the
status with wait(2). The parent is sent SIGCHLD.

A session leader that exits frees its controlling terminal; a pseudo
terminal's foreground group gets SIGHUP then.

libc's `exit()` runs the atexit functions and flushes stdio first, then
calls **_exit**.

The kernel keeps *code* as it is given. A code of 0 or more is an
exit status; a negative code is how the kernel records a death by a
signal (-9 for SIGKILL, -(sig + 128) when a core was dumped), so a
negative *code* reads to the parent as that signal. libc's `abort()`
uses this to end with SIGABRT. wait(2) gives only the low 8 bits of a
positive code.

If process 1 (init) exits, the machine halts.

## EXIT STATUS

**_exit** does not return.

## STANDARDS

POSIX.1. The status is a whole int to the kernel; wait(2) passes on
`code % 256` for a normal exit, as POSIX does, but a negative code is
reported as a death by a signal, which POSIX does not have.

## SEE ALSO

fork(2), wait(2), thread_create(2), kill(2), sh(1)
