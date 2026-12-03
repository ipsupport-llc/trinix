# STRINGS(1)

## NAME

strings - print the runs of printable characters in files

## SYNOPSIS

    strings [-a] [-n MIN] [-t FORMAT] [FILE...]

## DESCRIPTION

**strings** reads each FILE (the standard input when there is none, or
for a FILE `-`) and prints every run of at least MIN (default 4)
printable characters it finds, one run a line. It is a way to find
the text in a program or another binary file.

Printable characters are those of Unicode that are not control
characters, so text in any script is found, not only ASCII.

## OPTIONS

- **-a**: accepted; the whole file is always read.
- **-n** *MIN*: the shortest run to print.
- **-t** *FORMAT*: put the offset of each run in the file before it, in
  decimal (`d`), octal (`o`) or hexadecimal (`x`).

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed.

## EXAMPLES

    strings /bin/ls | grep usage
    strings -n 8 -t x core

## STANDARDS

POSIX strings, with -a, -n and -t. The old form `-NUMBER` for -n is not
taken. On trivm the file is read as chars (trytes), so a run is a run
of printable code points and the offsets count trytes; on riscv64 the
file is read as UTF-8 and the offsets count bytes.

## SEE ALSO

od(1), grep(1), tbytes(1)
