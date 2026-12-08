# SPLIT(1)

## NAME

split - cut a file into pieces

## SYNOPSIS

    split [-d] [-a LENGTH] [-b SIZE | -l LINES] [FILE [PREFIX]]

## DESCRIPTION

**split** copies FILE (or the standard input, when FILE is missing or
`-`) into new files of 1000 lines each, the last one holding what is
left. The files are named PREFIX (default `x`) followed by a suffix of
two letters counting up: `xaa`, `xab`, ... `xzz`. When the suffixes are
used up, **split** stops with an error.

## OPTIONS

- **-l** *LINES*: put LINES lines in each file.
- **-b** *SIZE*: put SIZE characters in each file instead of counting
  lines. SIZE may end in `k` (times 1024), `m` (1024 squared), `g`
  (1024 cubed) or `b` (512).
- **-a** *LENGTH*: use suffixes LENGTH characters long.
- **-d**: use digits for the suffixes (`x00`, `x01`, ...) instead of
  letters.

## EXIT STATUS

0 on success, 1 on an error (the input could not be read, a file could
not be made, the suffixes ran out).

## EXAMPLES

    split -l 500 big.log part.
    split -b 100k -a 3 image.tar img
    cat part.* > big.log

## STANDARDS

POSIX split, with -a, -b and -l; -d is an addition. The prefix and
suffix together may not be longer than `NAME_MAX`, which on trinix is
255 characters. On trivm -b counts chars (trytes), not bytes; on
riscv64 it counts bytes.

## SEE ALSO

cat(1), head(1), tail(1)
