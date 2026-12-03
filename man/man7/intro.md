# INTRO(7)

## NAME

intro - the trinix manual

## SYNOPSIS

    man NAME            a page
    man -k WORD         the pages about WORD
    man N intro         this kind of page for section N

## DESCRIPTION

trinix is a Unix-like operating system written for trivm, a computer
that counts in balanced ternary, and built for riscv64 too. Its manual
has a page for every command, system call and file format of the base
system, in sections:

| section | what | start with |
|---|---|---|
| 1 | commands | sh(1), ls(1), man(1) |
| 2 | system calls | intro(2), open(2), fork(2) |
| 3 | the library: what trinix adds | tbytes(3), tern(3), tnn(3) |
| 4 | devices | tty(4), console(4), disk(4) |
| 5 | file formats | passwd(5), rc.conf(5), pkg.conf(5) |
| 7 | overviews | hier(7), ternary(7), man(7) |
| 8 | administration | rc(8), service(8), pkg(8), shutdown(8) |

Where to look:

- **man** first: `man ls`, `man 2 read`, `man -k network`. The page of
  each command says what of POSIX it does and leaves out.
- **help** in sh(1): the shell in one screen.
- **The handbook**, /usr/share/doc/handbook: how to use the system,
  chapter by chapter (`mdv /usr/share/doc/handbook/README.md`).
- **The reference**, /usr/share/doc/reference: the contracts of the
  kernel (OS.md), the network (NET.md), the machines (ISA.md,
  ISA-RV64.md), the toolchain (TOOLCHAIN.md) and Tryton (TRYTON.md).
- /usr/share/doc/welcome: what trinix is, why, and what to try.

Packages bring their pages with them (in /pkg/share/man): `man screen`
after the package is installed.

## FILES

- /usr/share/man/manN/NAME.md: the base's pages.
- /pkg/share/man/manN/NAME.md: the installed packages' pages.

## STANDARDS

The sections are those of the BSD manual, without 6 (games) and 9 (the
kernel's internals, which /usr/share/doc/reference/OS.md and the
sources describe). The pages are Markdown (man(7)).

## SEE ALSO

man(1), man(7), hier(7), ternary(7), sh(1), intro(2)
