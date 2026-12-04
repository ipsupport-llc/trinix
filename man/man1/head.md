# HEAD(1)

## NAME

head - print the first lines of files

## SYNOPSIS

    head [-n N | -N] [FILE...]

## DESCRIPTION

**head** prints the first N lines (10 by default) of each FILE, or of
the standard input. With more than one FILE, each one is introduced by
a line `==> FILE <==`, after an empty line between them.

## OPTIONS

- **-n** *N*, **-***N*: print N lines.

## EXIT STATUS

0, or 1 when a file could not be read.

## EXAMPLES

    head /etc/passwd
    head -n 3 *.md
    ls -t | head -5

## STANDARDS

POSIX head; -N is an extension.

## SEE ALSO

tail(1), sed(1), more(1)
