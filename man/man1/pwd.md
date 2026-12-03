# PWD(1)

## NAME

pwd - print the current directory

## SYNOPSIS

    pwd [-L | -P]

## DESCRIPTION

**pwd** prints the absolute path of the current directory.

By default (-L) it prints the value of PWD when that is an absolute
path naming the current directory, which keeps the symbolic links the
shell went through with `cd`; otherwise it prints the path the system
gives, with no symbolic links in it.

sh(1) has a pwd builtin, which is what a command line typed at the
shell runs; this page describes the program /bin/pwd.

## OPTIONS

- **-L**: prefer PWD, as above (the default).
- **-P**: print the path with no symbolic links, ignoring PWD.

When both are given, the last one counts.

## EXIT STATUS

0 on success, 1 when the current directory could not be found or the
output could not be written.

## ENVIRONMENT

- **PWD**: the current directory as the shell keeps it.

## EXAMPLES

    pwd
    pwd -P

## STANDARDS

POSIX pwd, with -L and -P.

## SEE ALSO

sh(1), readlink(1), getcwd(2), chdir(2)
