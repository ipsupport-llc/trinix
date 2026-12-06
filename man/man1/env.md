# ENV(1)

## NAME

env - run a command in a changed environment

## SYNOPSIS

    env [-i] [-u NAME]... [NAME=VALUE]... [COMMAND [ARG...]]

## DESCRIPTION

**env** changes its environment as the options and the NAME=VALUE
arguments say, then runs COMMAND with ARGs in it, found through PATH.
Without COMMAND it prints the environment, one `NAME=VALUE` to a line.

## OPTIONS

- **-i**: start from an empty environment.
- **-u** *NAME*: remove NAME from the environment.

## EXIT STATUS

Without COMMAND, 0, or 1 on an error. With COMMAND, its exit status;
126 when it was found but could not be run, 127 when it was not
found.

## ENVIRONMENT

- **PATH**: where COMMAND is looked for.

## EXAMPLES

    env                         # print the environment
    env TERM=dumb vi notes.txt  # one variable changed for one command
    env -i PATH=/bin:/usr/bin sh   # a shell with a clean environment
    env -u LOGNAME logname         # the name from /etc/passwd

## STANDARDS

POSIX env, with -u as well.

## SEE ALSO

printenv(1), sh(1), execve(2)
