# ECHO(1)

## NAME

echo - print its arguments

## SYNOPSIS

    echo [-n] [STRING...]

## DESCRIPTION

**echo** prints its arguments separated by single spaces and followed
by a newline. A first argument `-n` leaves the newline out. Nothing
else is an option, and backslashes are printed as they are: `\n` is
two characters, not a newline. printf(1) is the command for escapes
and formats.

sh(1) has an echo of its own that behaves the same; /bin/echo is the
program run from elsewhere (env(1), find -exec, xargs(1)).

## EXIT STATUS

0, or 1 when the output cannot be written.

## EXAMPLES

    echo hello, world
    echo -n 'name: '; read name
    echo $PATH

## STANDARDS

POSIX leaves `-n` and backslashes to the implementation; this echo
takes -n and treats backslashes as ordinary characters, unlike the
XSI echo, which expands them.

## SEE ALSO

printf(1), sh(1)
