# WHICH(1)

## NAME

which - find a program in the PATH

## SYNOPSIS

    which [-a] NAME...

## DESCRIPTION

For each NAME, **which** looks through the directories of PATH, in
their order, for an executable regular file of that name and prints
its path: the one the shell would run for a command NAME. A NAME with a
`/` in it is checked as it is, without PATH.

Shell builtins, functions and aliases are not found: **which** knows
only files. sh(1)'s `type` builtin also knows those.

## OPTIONS

- **-a**: print every match in PATH, not only the first.

## EXIT STATUS

0 when every NAME was found, 1 when some were, 2 when none was, 3
when PATH is not set.

## ENVIRONMENT

- **PATH**: the directories to look in, separated by colons.

## EXAMPLES

    which sh
    which -a ls
    [ -n "$(which gzip 2>/dev/null)" ] && echo have gzip

## STANDARDS

Not in POSIX, which has `command -v` for this; it is the program of
the BSD systems.

## SEE ALSO

sh(1), man(1), env(1)
