# UNEXPAND(1)

## NAME

unexpand - turn spaces into tabs

## SYNOPSIS

    unexpand [-a] [-t TABLIST] [FILE...]

## DESCRIPTION

**unexpand** copies each FILE (or the standard input, when there is
none or a FILE is `-`) to the standard output, writing the blanks at
the start of each line with as many tabs as will do, and spaces for
the rest. Tab stops are every 8 columns unless -t says otherwise. A
backspace moves back one column.

## OPTIONS

- **-a**: replace blanks everywhere in the line, not only at its
  start, wherever they reach a tab stop.
- **-t** *TABLIST*: the tab stops, separated by commas or blanks:
  one number N for a stop every N columns, or several, in increasing
  order, for stops at those columns. -t implies -a.

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed.

## EXAMPLES

    unexpand indented.txt > tabbed.txt
    unexpand -t 4 code.c

## STANDARDS

POSIX unexpand, with -a and -t. Each character counts as one column,
also those that take two or none on a terminal.

## SEE ALSO

expand(1), tr(1)
