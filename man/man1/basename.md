# BASENAME(1)

## NAME

basename - the last part of a path name

## SYNOPSIS

    basename PATH [SUFFIX]

## DESCRIPTION

**basename** prints PATH without the directories before its last
component and without slashes at its end. When SUFFIX is given and the
name ends with it, the suffix is taken off as well, unless it is the
whole name. An empty PATH prints an empty line; `/` prints `/`.

## EXIT STATUS

0, or 1 for a wrong command line or an error writing the output.

## EXAMPLES

    basename /usr/share/man/man1/ls.md       # ls.md
    basename /usr/share/man/man1/ls.md .md   # ls
    basename /usr/lib/                       # lib

## STANDARDS

POSIX basename, with nothing added or left out.

## SEE ALSO

dirname(1), sh(1)
