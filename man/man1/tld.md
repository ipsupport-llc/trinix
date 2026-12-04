# TLD(1)

## NAME

tld - the linker and library maker

## SYNOPSIS

    tld [--target=NAME] [-o FILE] [-r] [-s] [-b BASE] [-e SYMBOL]
        [-M MAP] [-K MAP] FILE...
    tld -A LIB.a OBJECT...
    tld -A LIB.a @LIST

## DESCRIPTION

**tld** links objects made by tas(1) into an executable, by default
`a.out`. Its second form, with **-A**, makes a library.

Each FILE is read as it is named. A FILE whose name ends in `.a` is a
library: after the objects are read, a member of a library is linked
only if it defines a symbol that is still undefined, and the first
member that defines a name provides it. Every other FILE is linked
whole.

tld resolves every global symbol, lays out the sections, patches the
relocations and writes the result. An undefined symbol, a global
defined twice and a value too large for its field are errors; tld
then writes nothing. The linker defines `_text`, `_etext`, `_data`,
`_edata`, `_bss` and `_end` (the start of text, its end, and so on).
The program starts at `_start` unless -e names another symbol.

Without `--target`, tld links for riscv64 when it runs in trinix on
riscv64, and for trivm everywhere else. `--target` must come before
the files, which are read in the format of the target in effect.

### trivm

Objects are TOB3 and libraries TLIB, streams of words (8 bytes on the
host, 3 trytes in trinix). A program's text starts at 2187, the start
of page 1, so that page 0 stays unmapped and catches null pointers;
data starts at the next page and bss follows it. The output is a TRX
executable: eight header words (the magic number 3^14, the entry, the
text base and size, the data base and size, the bss size, a raw flag),
the text, the data, and, unless -s or -r, a table of the symbols for
tdb(1) and crash reports, which the loader does not read.

### riscv64

Objects are TOB8 and libraries TLIB8, the same layouts in bytes.
Sections are aligned as the objects ask. The output is a static ELF64
executable (EM\_RISCV) with two program headers, text (read and
execute) and data with bss (read and write), and, unless -s, the
sections `.symtab` and `.strtab`. The default base is 0x80000000,
where trivm's RV64 core has its memory; cc(1) passes `-b 65536` for
programs, which trinix loads at 0x10000.

### Libraries

`tld -A LIB.a OBJECT...` writes LIB.a: an index of the members' global
names, then the objects unchanged. With `@LIST` the object names are
read from the file LIST, separated by white space, for lists longer
than a command line may be. The linker reads the index and then only the members it
needs. A plain concatenation of objects (`cat a.o b.o > lib.a`) is a
library too, only slower to read.

### Link maps

`-M MAP` writes a map: a first line with the entry and the bounds of
text, data and bss, then per object linked its text, data and bss
addresses and its file name (with the member's module in parentheses
for a library member), followed by its symbols, one `ADDRESS NAME` per
line. Local symbols appear as `module$name`.

`-K MAP` reads such a map and takes each global symbol in it as
defined at its address. insmod(8) links a kernel module this way, with
`-r`, at the address the kernel gives it, against the running kernel's
/boot/kernel.map.

## OPTIONS

- **--target=***NAME*: link for NAME, `trivm` or `riscv64`.
- **-o** *FILE*: the output (default `a.out`).
- **-r**: one image for a boot loader, the kernel or a module: text,
  data and bss packed together from the base, bss as zeros, and no
  symbol table. On trivm it is a TRX file with the raw flag set, on
  riscv64 the bare bytes. The base is 0 unless -b says otherwise.
- **-s**: leave out the symbol table.
- **-b** *BASE*: the address of the text, decimal or `0x` hexadecimal.
- **-e** *SYMBOL*: the entry point (default `_start`).
- **-M** *MAP*: write a link map to MAP.
- **-K** *MAP*: take the global symbols of MAP as defined.
- **-A** *LIB.a*: make a library of the objects that follow, or of
  those named in `@LIST`; `--target` may stand anywhere after it.

## EXIT STATUS

0 on success; 1 on any error (a file that cannot be read or is not an
object of the target, an undefined or duplicate symbol, a value out of
range), with a message on standard error.

## FILES

- `/usr/lib/crt0.o`, `/usr/lib/libc.a`: what cc(1) links into every
  program.
- `/boot/kernel.map`: the running kernel's map, for -K.
- `/usr/share/doc/reference/TOOLCHAIN.md`, `TOOLCHAIN-RV64.md`: the
  formats TOB3, TLIB, TRX, TOB8, TLIB8 and the ELF64 layout, field by
  field.

## EXAMPLES

    tld -o hello /usr/lib/crt0.o hello.o /usr/lib/libc.a
    tld -A libutil.a str.o list.o map.o
    tld -s -M prog.map -o prog /usr/lib/crt0.o main.o /usr/lib/libc.a

## STANDARDS

Not in POSIX. tld takes no `-l` or `-L`: libraries are named by path.
`-A` does what `ar rcs` does elsewhere, for tld's own library format;
there is no ar. The formats are trinix's own, except the ELF64
executables of riscv64, which other tools can read. There is no
dynamic linking, no shared library and no linker script.

## SEE ALSO

cc(1), tas(1), trc(1), tdb(1), insmod(8)
