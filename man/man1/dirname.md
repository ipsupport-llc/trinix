# DIRNAME(1)

## NAME

dirname - the directory part of a path name

## SYNOPSIS

    dirname PATH

## DESCRIPTION

**dirname** prints PATH without its last component and the slashes
before it: the directory that holds it. A name without a slash gives
`.`, and `/` gives `/`.

## EXIT STATUS

0, or 1 for a wrong command line or an error writing the output.

## EXAMPLES

    dirname /usr/share/man/man1/ls.md   # /usr/share/man/man1
    dirname ls.md                       # .
    cd "$(dirname "$0")"                # a script goes where it lives

## STANDARDS

POSIX dirname, with nothing added or left out.

## SEE ALSO

basename(1), sh(1)
