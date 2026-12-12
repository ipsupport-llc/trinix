# TERM-EXAMPLE(1)

## NAME

term-example - demonstrate Tryton's terminal module

## SYNOPSIS

    ty term.ty

## DESCRIPTION

The example source is tests/ty/term.ty. Copy it into trinix and run it
with ty(1). It uses the term runtime module for raw mode, decoded keys,
a scrolling view, a history line editor, a status line, colours and a
one-key yes/no/all question. With redirected input or output it prints
widget checks instead of opening a screen. Under CPython, run it with
tests/ty/pyrun.py, which loads the module's Python twin.

Enter appends text to the view. Up and Down recall history; Left and
Right, Home and End, Backspace and Delete edit. Ctrl-U clears to the
left, Ctrl-K to the right. PgUp and PgDn scroll. A question mark opens
a prompt: y, n or a answers. Ctrl-C clears the input; Ctrl-D or an
empty Enter exits. Resizing redraws the screen. Exit and terminating
signals restore the terminal.

## EXIT STATUS

0 on normal completion.

## STANDARDS

This is a Tryton example using POSIX terminal interfaces and ANSI
terminal output. It is not a POSIX command.

## SEE ALSO

ty(1), agent(1)
