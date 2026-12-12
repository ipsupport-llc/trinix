# GETPID(2)

## NAME

getpid, getppid, gettid - process, parent and thread ids

## SYNOPSIS

    #include <unistd.h>

    int getpid(void);
    int getppid(void);

    #include <pthread.h>

    int gettid(void);

## DESCRIPTION

**getpid** returns the process id of the caller. It is the same in
every thread of the process.

**getppid** returns the pid of the parent. When the parent has ended,
the process belongs to init and getppid returns 1.

**gettid** returns the calling thread's own id. The first thread of a
process, its leader, has a tid equal to the pid; threads made later
have tids of their own from the same number space as pids.

## EXIT STATUS

The id. These calls do not fail.

## STANDARDS

getpid and getppid are POSIX.1. gettid is as on Linux.

## SEE ALSO

fork(2), thread_create(2), setpgid(2), setsid(2), procinfo(2), ps(1)
