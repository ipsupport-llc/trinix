# CLEAR(1)

## NAME

clear - clear the terminal screen

## SYNOPSIS

    clear

## DESCRIPTION

**clear** writes the two ANSI escape sequences that move the cursor to
the top left corner and erase the screen (`ESC [H` and `ESC [2J`). It
takes no arguments; any it is given are ignored.

It does not look at TERM or the termcap database: the sequences are
the ones trinix's console, its pseudo-terminals and the usual terminal
emulators understand.

## EXIT STATUS

0.

## STANDARDS

Not in POSIX. Other systems' clear looks up the terminal's clear
capability by TERM; this one always writes the ANSI sequences.

## SEE ALSO

tty(1), console(4), termcap(5)
