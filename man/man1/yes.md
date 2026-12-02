# YES(1)

## NAME

yes - print a line again and again

## SYNOPSIS

    yes [STRING]

## DESCRIPTION

**yes** prints STRING (by default `y`) and a newline, over and over,
until it is killed or its output is closed. It answers the questions
of a program that asks many.

Only the first argument is used; to repeat several words, quote them
as one.

## EXIT STATUS

**yes** does not end by itself. When it writes to a pipe that has been
closed, it is killed by the SIGPIPE signal.

## EXAMPLES

    yes | rm -i *.tmp
    yes n | head -3
    yes 'hello world' | head -n 2

## STANDARDS

Not in POSIX; it is the program every Unix-like system has. Others
join all their arguments with spaces; this one prints the first.

## SEE ALSO

head(1), seq(1)
