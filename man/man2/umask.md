# UMASK(2)

## NAME

umask - the mask for new files' permissions

## SYNOPSIS

    #include <sys/stat.h>

    long umask(long mask);

## DESCRIPTION

**umask** sets the process's file creation mask to the low nine bits of
*mask* and returns the old one. A file or directory made by open(2),
mkdir(2) or a socket's bind gets its mode with the mask's bits taken
out: with the usual mask 022, a file asked for 0666 is made 0644.
Symbolic links always have mode 0777.

The mask is per process (a change in one thread is seen by all) and
fork(2) and execve(2) keep it. init starts with 022.

## EXIT STATUS

The old mask. umask does not fail.

## STANDARDS

POSIX.1.

## SEE ALSO

open(2), mkdir(2), chmod(2), socket(2), sh(1)
