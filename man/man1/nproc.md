# NPROC(1)

## NAME

nproc - print the number of processors

## SYNOPSIS

    nproc

## DESCRIPTION

**nproc** prints the number of harts (hardware threads: the processors
of trivm and of riscv64) the system runs on, which is the number of
`processor` lines in /proc/cpuinfo. When that file cannot be read or
has no such line, it prints 1. Arguments are ignored.

## EXIT STATUS

0.

## FILES

- `/proc/cpuinfo`: one `processor` entry per hart
  (/usr/share/doc/reference/OS.md).

## EXAMPLES

    nproc
    TRILM_THREADS=$(nproc) trilm Once upon a time

## STANDARDS

Not in POSIX; GNU coreutils has a program of this name. This one has
none of its options (--all, --ignore): every hart the kernel started
is counted, and all of them are open to every process.

## SEE ALSO

top(1), uptime(1), trilm(1)
