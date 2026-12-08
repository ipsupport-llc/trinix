# PR(1)

## NAME

pr - set files in pages, with headers or in columns

## SYNOPSIS

    pr [+PAGE] [-COLUMN] [-adFmprt] [-e[CHAR][GAP]] [-h HEADER] [-i[CHAR][GAP]]
       [-l LINES] [-n[CHAR][WIDTH]] [-o OFFSET] [-s[CHAR]] [-w WIDTH] [FILE...]

## DESCRIPTION

**pr** copies each FILE (standard input when there is none, or for
`-`) to standard output in pages. A page is 66 lines: a header of
five (two blank lines, a line with the date, the file's name and
`Page N`, two blank lines), the text, and a trailer of five blank
lines. The date is the file's modification time (the current time for
standard input), as `Nov  6 14:05 2026`.

With **-COLUMN** the text is set in that many columns, filled down
each column and then across (with **-a**, across each line first); the
last page's columns are balanced. With **-m** each FILE gets a column
of its own, side by side, line by line. The columns share the page
width, 72 characters, and a line too long for its column is cut;
**-s** separates the columns by a character instead of padding them
with spaces.

Each file starts a page of its own and its page numbers start at 1. A
file that cannot be opened is reported, and the others are printed.

Widths count characters: a tryte on trivm, a whole UTF-8 sequence on
riscv64.

## OPTIONS

The options may come before or after the files.

- **+***PAGE*: begin with page PAGE (the earlier ones are read and not
  printed).
- **-***COLUMN*: set the text in COLUMN columns.
- **-a**: with -COLUMN, fill the columns across, line by line.
- **-d**: double-space the text.
- **-e**[*CHAR*][*GAP*]: expand the input's CHAR (a tab) to tab stops
  every GAP (8) columns.
- **-F**, **-f**: end each page with a form feed instead of blank
  lines; with -t too, where pages otherwise run on.
- **-h** *HEADER*: use HEADER in the header instead of the file's name.
- **-i**[*CHAR*][*GAP*]: in the output, replace runs of spaces that
  reach a tab stop every GAP (8) columns with CHAR (a tab).
- **-l** *LINES*: the page's length (66). With 10 or fewer, there is no
  header or trailer.
- **-m**: print all the FILEs at once, one in each column; the header
  has no file name.
- **-n**[*CHAR*][*WIDTH*]: number the lines, in WIDTH (5) digits followed
  by CHAR (a tab; in columns, a space). With -m a line gets one
  number.
- **-o** *OFFSET*: indent every line by OFFSET spaces.
- **-p**: when the output is a terminal, ring the bell and wait for a
  newline from /dev/tty before each page.
- **-r**: say nothing about files that cannot be opened.
- **-s**[*CHAR*]: separate the columns with CHAR (a tab); the width is
  then 512 unless -w is given.
- **-t**: no header and no trailer; the text runs on without page
  breaks.
- **-w** *WIDTH*: the width of a line of columns (72).

## EXIT STATUS

0; 1 when a file could not be opened; 2 for a wrong command line,
among them a width, gap, offset, length or number of columns above
100000.

## EXAMPLES

    pr -h "notes" notes.txt | more
    pr -3 -t words             # three columns
    pr -m -t old new           # side by side
    pr -n -t prog.c            # numbered lines
    ls /bin | pr -4 -t -w 80

## STANDARDS

POSIX pr. The header's date has the year (`%b %e %H:%M %Y`) and is
the file's modification time (the current time for standard input and
with -m). pr counts
code points, not display widths: a character that takes two columns
on the screen counts as one. The date is in the C locale's form.

## SEE ALSO

more(1), cols(1), fold(1), nl(1), expand(1)
