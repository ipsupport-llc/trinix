# TDB(1)

## NAME

tdb - look into a core file after a crash

## SYNOPSIS

    tdb [CORE [PROGRAM]]
    tdb CORE [PROGRAM] x ADDRESS|SYMBOL [N]
    tdb CORE [PROGRAM] sym ADDRESS|SYMBOL
    tdb CORE [PROGRAM] heap
    tdb CORE [PROGRAM] find VALUE

## DESCRIPTION

A process killed by a fault, or by SIGQUIT, SIGILL, SIGABRT, SIGFPE or
SIGSEGV whose action is the default, leaves a core file: its
registers, the cause of the fault, the program's path and every
writable page (data, bss, heap and stack). The file is named by the
sysctl `kernel.core_pattern`, `core` in the working directory by
default, or `/tmp/core.PID` when that cannot be written; the console
message names it. `sysctl kernel.core_dumps=0` turns core files off
for everyone, `ulimit -c 0` in sh(1) for a shell and its children.

**tdb** reads a core file (CORE, by default `core`) and the symbol
table that tld(1) appended to the program. PROGRAM defaults to the
path recorded in the core; give it when the program has moved. A
program linked with `tld -s` has no symbols, and tdb then shows bare
addresses.

Without a command, tdb reports what happened: the program, its pid and
uid, the signal and the cause (a page fault on a read or a write, an
illegal instruction, a division by zero, a privileged operation, a
misaligned access) with the faulting address; the pc and its function;
the registers r1 to r23, sp, fp and lr; and a backtrace of up to 64
frames, found by following the frame pointer chain, each line an
address and `function+offset`.

An ADDRESS is a number, decimal, `0x` hexadecimal or octal with a
leading 0. A SYMBOL is a global name, or a local one either as
`module$name` or as the part after the `$`. Addresses count trytes,
and a word is 3 trytes.

## COMMANDS

- **x** *ADDRESS*|*SYMBOL* [*N*]: N words of memory from there (8 by
  default), each with its address, its value and the symbol it falls
  in. Memory that is not in the core (the text, unmapped pages) says
  so.
- **sym** *ADDRESS*|*SYMBOL*: the symbol and offset of an address, or
  the address of a symbol.
- **heap**: walk libc's free list (the symbol `freelist`): each free
  block's address, size and successor, out-of-order or broken links
  marked, and the totals; then the counts of the per-size lists of
  small blocks (`small`).
- **find** *VALUE*: every address in the core whose word equals VALUE
  (a decimal number), with its symbol: who still points at a block.

## EXIT STATUS

0 when the report or the command was printed; 1 when the core cannot
be read, is not a core, comes from another machine, or (for heap) has
no free list or a broken one; 2 for a wrong command line.

## ENVIRONMENT

tdb reads none. A program run with **MALLOC\_CHECK**=1 has libc's
allocator check itself: canaries after each block, freed blocks
poisoned and not reused, the free list walked on every call. A
violation aborts the program, which leaves a core for tdb.

## FILES

- `core`, `/tmp/core.PID`: core files, by default.
- `/usr/share/doc/reference/OS.md`: the core format, under "Crashes
  and core dumps".

## EXAMPLES

    tdb                          # ./core, the program it names
    tdb /tmp/core.42 ./prog      # with the program's symbols
    tdb core x counter 4         # four words at a variable
    tdb core sym 3120            # which function holds an address
    tdb core find 5466           # who points at the block at 5466
    MALLOC_CHECK=1 ./prog; tdb core heap

## STANDARDS

Not in POSIX. tdb is a post-mortem tool only: it does not run or stop
programs, set breakpoints or know C's types and lines. It reads trivm's
cores (and refuses one from another machine); on riscv64 the kernel
writes cores of its own layout, with f0 to f31 and fcsr, which tdb
does not read.

## SEE ALSO

sh(1), cc(1), tld(1), sysctl(8), sigaction(2), kill(2)
