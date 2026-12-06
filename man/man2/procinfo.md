# PROCINFO(2)

## NAME

procinfo - read a slot of the process table

## SYNOPSIS

    #include <trinix.h>

    struct procinfo { long pid, ppid, state, pages, cputicks; char name[16]; };
    int procinfo(int slot, struct procinfo *pi);
    #define NPROC 64

## DESCRIPTION

**procinfo** copies what the kernel knows of the process table's slot
*slot* (0 to NPROC - 1) into *pi*. Each thread takes a slot of its
own, so a process with threads fills several.

- `state`: 0 unused, 1 runnable, 2 running, 3 sleeping, 4 zombie, 5
  stopped (job control, kill(2)). For
  an unused slot the other fields are 0.
- `pid`, `ppid`: the process and its parent.
- `pages`: the pages of memory the process uses.
- `cputicks`: the CPU time it has used, in 10 ms ticks.
- `name`: the last component of the program's path, up to 15 chars.

Anyone may read any slot. top(1) walks the slots with this call; ps(1)
reads /proc, which has more. libc's `times()` and `getrusage()` use it
for the CPU time.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *slot* is outside 0 to NPROC - 1.
- **EFAULT**: *pi* is outside the process.

## STANDARDS

procinfo is trinix's own.

## SEE ALSO

getpid(2), uptime(2), ps(1), top(1)
