# FOLD(1)

## NAME

fold - break long lines

## SYNOPSIS

    fold [-bs] [-w WIDTH | -WIDTH] [FILE...]

## DESCRIPTION

**fold** copies each FILE (or the standard input) to the standard
output, breaking every line longer than WIDTH columns (80 by default)
by putting in newlines, so that no line is wider. A tab advances to
the next multiple of 8 columns, a backspace goes one column back and
a carriage return goes to the first column.

## OPTIONS

- **-b**: count bytes instead of columns; tabs, backspaces and
  carriage returns count as one each.
- **-s**: break after the last blank within the width, so that words
  stay whole; a line with no blank there is broken at the width.
- **-w** *WIDTH*, **-***WIDTH*: the width of the lines.

## EXIT STATUS

0, or 1 when a file could not be read or holds invalid text.

## EXAMPLES

    fold -w 72 letter.txt
    fold -s -60 notes.txt

## STANDARDS

POSIX fold; -WIDTH is an extension. On
trivm a byte is a tryte, which holds a whole character, so -b counts
characters.

## SEE ALSO

expand(1), cols(1), cut(1)
