# COLS(1)

## NAME

cols - put lines into columns

## SYNOPSIS

    cols [-c CHARS] [FILE...]

## DESCRIPTION

**cols** reads the lines of each FILE (or of the standard input) and
prints them in as many columns as fit the width of the screen, filled
downwards, column after column, like a list of names. Every column is
as wide as the longest line, and one space separates them.

The width is CHARS when -c gives it; else the value of COLUMNS; else
the width of the terminal on the standard output; else 65.

## OPTIONS

- **-c** *CHARS*: make the output at most CHARS characters wide.

## EXIT STATUS

0, or 1 when a file could not be read.

## ENVIRONMENT

- **COLUMNS**: the width, when -c is not given.

## EXAMPLES

    ls /bin | cols
    cols -c 40 words.txt

## STANDARDS

Not in POSIX: cols is suckless's own, like the column command of
other systems without its options.

## SEE ALSO

ls(1), fold(1), paste(1)
