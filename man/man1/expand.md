# EXPAND(1)

## NAME

expand - turn tabs into spaces

## SYNOPSIS

    expand [-i] [-t TABLIST] [FILE...]

## DESCRIPTION

**expand** copies each FILE (or the standard input) to the standard
output with every tab replaced by the spaces that reach the next tab
stop. Tab stops are every 8 columns unless -t says otherwise. A
backspace moves back one column.

## OPTIONS

- **-i**: replace only the tabs at the start of a line, before
  anything but spaces and tabs; leave the others.
- **-t** *TABLIST*: one number N puts a tab stop every N columns.
  Several numbers, separated by commas or blanks and increasing, are
  the columns of the tab stops; a tab past the last one becomes a
  single space.

## EXIT STATUS

0, or 1 when a file could not be read or TABLIST is wrong.

## EXAMPLES

    expand -t 4 main.c > main.spaces.c
    expand -t 4,12,40 table.txt
    expand -i -t 2 indented.txt

## STANDARDS

POSIX expand; -i is an extension.

## SEE ALSO

unexpand(1), fold(1), cols(1)
