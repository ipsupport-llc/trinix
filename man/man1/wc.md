# WC(1)

## NAME

wc - count lines, words and characters

## SYNOPSIS

    wc [-c | -m] [-lw] [FILE...]

## DESCRIPTION

**wc** counts the newlines, the words and the bytes of each FILE (or
of the standard input, when there is none or a FILE is `-`) and
prints them on one line, in that order and separated by single
spaces, followed by the FILE's name. A word is a run of characters
that are not white space. With more than one FILE a last line gives
the totals, named `total`.

With options only the counts asked for are printed, still in the order
lines, words, characters.

## OPTIONS

- **-l**: count lines (newline characters).
- **-w**: count words.
- **-c**: count bytes.
- **-m**: count characters.

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed.

## EXAMPLES

    wc -l /etc/passwd
    ls | wc -l
    wc -m notes.txt

## STANDARDS

POSIX wc. The counts are not padded to a width. On riscv64 -c counts
bytes and -m UTF-8 characters, so a non-ASCII text has more of the
first. On trivm a file is chars (trytes) and each char is one
character, so -c and -m give the same count, the file's size in
trytes; for the size the text would have as bytes elsewhere, count
its byte view: `tbytes FILE | wc -c`.

## SEE ALSO

tbytes(1), du(1), ls(1)
