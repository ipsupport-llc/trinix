# OD(1)

## NAME

od - dump files in octal, decimal, hexadecimal or as characters

## SYNOPSIS

    od [-bdosvx] [-A BASE] [-E | -e] [-j SKIP] [-N COUNT] [-t TYPE]... [FILE...]

## DESCRIPTION

**od** writes the FILEs, read one after another as one stream (the
standard input when there is none, or for a FILE `-`), as lines of
numbers or characters. Each line starts with the address of its first
unit, then shows 16 units (more when a type's size does not divide 16)
in each of the types asked for, one row per type; the rows of one line
after the first are indented. A last line holds the address just past
the end.

Without a type option the units are shown as octal numbers of four
units each.

Every line is shown, even when it repeats the one before (other
systems print `*` for a run of equal lines).

## OPTIONS

- **-A** *BASE*: the base of the addresses: `o` octal (the default),
  `d` decimal, `x` hexadecimal, `n` none.
- **-t** *TYPE*: a type to show, one or more letters, each with an
  optional size after it:
  - `a`: a character by name (`nul`, `nl`, `sp`, `del`...), the top
    bit of an 8-bit value cleared;
  - `c`: a character, with `\0 \a \b \t \n \v \f \r` for those
    control characters and octal for any other that is not
    printable;
  - `d`, `o`, `u`, `x`: a decimal, octal, unsigned decimal or
    hexadecimal number (`d` is not sign-extended, so a negative number
    shows as its unsigned value, as with `u`). The size is a digit from 1 to 9 (units per
    number), or `C`, `S`, `I`, `L` for the size of a char, short, int
    or long; without one, the size of an int.
- **-b**: the same as `-t o1`.
- **-d**: the same as `-t u2`.
- **-o**: the same as `-t o2`.
- **-s**: the same as `-t d2` (see `d` above).
- **-x**: the same as `-t x2`.
- **-e**, **-E**: put numbers of several units together little-endian
  (-e) or big-endian (-E), instead of in the machine's own order.
- **-j** *SKIP*: skip SKIP units of the input first. SKIP may be given
  in hexadecimal (`0x...`) or octal (`0...`) and may end in `b` (times
  512), `k` (1024), `m` (1024 squared) or `g` (1024 cubed).
- **-N** *COUNT*: show no more than COUNT units, given as for -j.
- **-v**: accepted; every line is shown anyway.

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed.

## EXAMPLES

    od -t c /etc/motd
    od -A x -t x1 -N 64 file
    tbytes file | od -t x1      # the bytes a binary machine sees

## STANDARDS

POSIX od, with -A, -b, -d, -j, -N, -o, -s, -t, -v and -x; -e and -E
are additions. Missing: -c (write `-t c`), the floating types `-t f`, sizes of
more than one digit, the old offset operand (`od FILE +OFFSET`), and
the folding of repeated lines. The default without a type is four-unit
octal words where POSIX has two-unit ones (-o).

On trivm a unit is a char, a tryte, not a byte: the addresses and SKIP
and COUNT count trytes, and a one-unit type (-b, `-t c`, `-t x1`)
shows the whole value of each char, the code point of a text
character. Types of several units put chars together as if each were
8 bits wide, which gives sense only when every char is below 256. To
see a file as the bytes a binary machine would have, pass it through
tbytes(1) first. On riscv64 a unit is a byte.

## SEE ALSO

tbytes(1), strings(1), ternary(7)
