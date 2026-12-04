# PRINTENV(1)

## NAME

printenv - print the environment

## SYNOPSIS

    printenv [NAME...]

## DESCRIPTION

Without arguments **printenv** prints every variable of its
environment, one `NAME=value` a line. With NAMEs it prints the value of
each, one a line; a NAME that is not set prints nothing.

## EXIT STATUS

0 when every NAME was set, 1 when one was not, 2 when the output could
not be written.

## EXAMPLES

    printenv
    printenv HOME PATH

## STANDARDS

Not in POSIX (which has `env` without arguments for the first use);
it is the BSD program.

## SEE ALSO

env(1), sh(1)
