# CC(1)

## NAME

cc - compile and link C programs

## SYNOPSIS

    cc [-c | -S] [-v] [-nostdlib] [-o FILE] [-I DIR]... [-D NAME[=VALUE]]...
        FILE...

## DESCRIPTION

**cc** is the driver of trinix's toolchain. It runs trc(1), tas(1)
and tld(1) in turn on each FILE, by its suffix:

- `.c`: compiled by **trc** into assembly, assembled by **tas** into
  an object;
- `.tas`: assembled by **tas**;
- anything else (`.o` objects, `.a` libraries): handed to **tld** as
  it is.

Without -c or -S the objects are then linked into one program:
`/usr/lib/crt0.o` first, then the objects and libraries in the order
given, then `/usr/lib/libc.a`. The program is `a.out` unless -o names
it. On trivm it is a TRX executable; on riscv64 a static ELF64 file,
linked at 0x10000 (cc passes `-b 65536` to tld there).

The tools are found in PATH. cc passes no `--target`, so each builds
for the machine it runs on. A library besides libc is named as a file
(`/usr/lib/libtls.a`), in its place on the command line.

The intermediate assembly and object files of a run go to a directory
of its own, `/tmp/ccPID/N/` (N the number of the operand), so parallel
builds of files with the same name do not meet; cc removes them when
it is done.

## OPTIONS

- **-c**: compile and assemble only; each source gives `NAME.o` in the
  current directory (NAME its file name without the directory and
  suffix). Other operands are ignored.
- **-S**: compile only; each `.c` gives `NAME.tas` in the current
  directory.
- **-o** *FILE*: the program's name; with -c or -S and a single
  operand, the name of the object or the assembly.
- **-I** *DIR*, **-I***DIR*: passed to trc: also look for
  `#include` files in DIR (cc passes at most 15, trc uses the first
  7).
- **-D** *NAME*[=*VALUE*], **-D***NAME*[=*VALUE*]: passed to trc:
  define the macro NAME as VALUE, or as 1 (at most 15).
- **-nostdlib**: link neither crt0.o nor libc.a.
- **-v**: print each command on standard error before it runs.

Any other option is an error.

## EXIT STATUS

0 on success; 1 when trc, tas or tld failed (their messages say why);
2 for a wrong command line.

## ENVIRONMENT

- **PATH**: where trc, tas and tld are found.

## FILES

- `/usr/lib/crt0.o`: the start-up code, which calls main and exit.
- `/usr/lib/libc.a`: the C library, with the Tryton runtime and the
  helpers trc's code calls.
- `/usr/include`: the headers trc reads by default.
- `/tmp/ccPID/`: the intermediate files of one run.

## EXAMPLES

    cc hello.c -o hello && ./hello
    cc -c util.c && cc -o prog main.c util.o
    cc -DDEBUG -I include -o tool tool.c
    cc -o fetch fetch.c /usr/lib/libtls.a
    cc -v -S fib.c

## STANDARDS

POSIX names this program c99. Of c99's options cc takes -c, -o, -I
and -D, and -S as other systems' compilers do. It does not take -E
(there is no separate preprocessor), -g, -s, -O, -U, -L or -l: there
is no debugging information or optimization level, and libraries are
named by their paths. trc compiles the C described in trc(1), not all
of C99. -v and -nostdlib are as in gcc and clang.

## SEE ALSO

trc(1), tas(1), tld(1), make(1), tdb(1), ty(1)
