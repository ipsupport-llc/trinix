# CMP(1)

## NAME

cmp - compare two files byte by byte

## SYNOPSIS

    cmp [-l | -s] FILE1 FILE2

## DESCRIPTION

**cmp** compares FILE1 and FILE2. When they differ it prints where the
first difference is, `FILE1 FILE2 differ: byte N, line L`, counting
both from 1; when one file ends before the other it says
`EOF on NAME`. Identical files print nothing. Either name may be `-`,
the standard input.

## OPTIONS

- **-l**: print every difference, one to a line: the position in
  decimal and the two differing bytes in octal.
- **-s**: print nothing; only the exit status tells.

## EXIT STATUS

0 when the files are the same, 1 when they differ, 2 when a file
could not be read or the command line is wrong.

## EXAMPLES

    cmp old.bin new.bin
    cmp -s a b && echo same
    cmp -l a b | head

## STANDARDS

POSIX cmp. On trivm a byte is a tryte, one character of text:
positions count characters, and -l prints character codes.

## SEE ALSO

comm(1), cksum(1), md5sum(1)
