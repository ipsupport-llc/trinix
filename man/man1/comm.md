# COMM(1)

## NAME

comm - lines two sorted files have in common

## SYNOPSIS

    comm [-123] FILE1 FILE2

## DESCRIPTION

**comm** reads two sorted files and prints three columns: lines only
in FILE1, lines only in FILE2, and lines in both. The second column
is indented by a tab and the third by two (one less for each column
before it that is left out). Either name may be `-`, the standard
input.

The files must be sorted in the order of their bytes, as `sort` sorts
them; comm does not check.

## OPTIONS

- **-1**: leave out the lines only in FILE1.
- **-2**: leave out the lines only in FILE2.
- **-3**: leave out the lines in both.

## EXIT STATUS

0, or 1 when a file could not be read.

## EXAMPLES

    comm -12 a.txt b.txt       # only the lines in both
    comm -23 all.txt done.txt  # what is not done yet
    sort x > x.s; sort y > y.s; comm x.s y.s

## STANDARDS

POSIX comm.

## SEE ALSO

sort(1), uniq(1), join(1), cmp(1)
