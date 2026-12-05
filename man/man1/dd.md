# DD(1)

## NAME

dd - copy a file in blocks, converting it

## SYNOPSIS

    dd [OPERAND=VALUE...]

## DESCRIPTION

**dd** copies its input to its output, reading blocks of one size and
writing blocks of another, and can skip blocks at the start, stop
after a number of them and convert the data on the way. Its arguments
are operands of the form NAME=VALUE; there are no options.

When it is done, or when a read fails and conv=noerror goes on, dd
prints on the standard error how many whole and partial blocks it
read and wrote: `F+P records in` and `F+P records out`.

A SIZE is a number, optionally followed by `k` (times 1024) or `b`
(times 512); sizes joined by `x` are multiplied (`2x8k` is 16384).

## OPERANDS

- **if**=*FILE*: read FILE instead of the standard input.
- **of**=*FILE*: write FILE instead of the standard output. It is
  created if need be, and emptied unless seek= or conv=notrunc is
  given.
- **ibs**=*SIZE*: read blocks of SIZE (512 by default).
- **obs**=*SIZE*: write blocks of SIZE (512 by default).
- **bs**=*SIZE*: both. Without a conversion, each block is written as
  soon as it is read, whatever its size.
- **skip**=*N*: skip N input blocks first.
- **seek**=*N*: skip N blocks of the output first (blocks of ibs, see
  STANDARDS), cutting the output file there unless conv=notrunc.
- **count**=*N*: copy only N input blocks.
- **conv**=*LIST*: conversions, separated by commas:
  - `lcase`, `ucase`: letters to lower or upper case.
  - `swab`: swap each pair of bytes.
  - `noerror`: go on after a read error.
  - `notrunc`: do not empty the output file.
  - `sync`: fill each short input block with zeros to ibs.

## EXIT STATUS

0, or 1 on a bad operand or an error.

## EXAMPLES

    dd if=/dev/zero of=empty.img bs=2187 count=100
    dd if=disk.img of=part.img bs=2187 skip=10 count=5
    dd if=notes.txt conv=ucase
    dd if=/dev/random bs=16 count=1 | od -x

## STANDARDS

POSIX dd without cbs= and the conversions ascii, ebcdic, ibm, block
and unblock. seek= counts blocks
of ibs where POSIX counts blocks of obs; it is the same with bs=.

On trivm a byte is a tryte, so sizes and counts are in trytes;
a disk block on trinix is 2187 trytes.

## SEE ALSO

cp(1), od(1), split(1), disk(4), zero(4), random(4)
