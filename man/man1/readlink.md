# READLINK(1)

## NAME

readlink - print where a symbolic link points

## SYNOPSIS

    readlink [-fn] PATH

## DESCRIPTION

**readlink** prints the contents of the symbolic link PATH: the path
it points to, as it was written when the link was made.

## OPTIONS

- **-f**: print instead the absolute path PATH names, with every `.`,
  `..` and symbolic link along it resolved (following up to 32 links).
  PATH need not be a link, but every part of it must exist.
- **-n**: print no newline after the path.

## EXIT STATUS

0 on success; 1 when PATH is not a symbolic link (without -f), does
not lead to an existing file (with -f), or the output could not be
written.

## EXAMPLES

    readlink /bin/sh
    readlink -f ../lib/x
    cd "$(dirname "$(readlink -f "$0")")"

## STANDARDS

The readlink of the BSD and GNU systems, with -f and -n and without
their other options; POSIX's readlink has -n. Only one PATH is
taken.

## SEE ALSO

ln(1), pwd(1), readlink(2), symlink(2)
