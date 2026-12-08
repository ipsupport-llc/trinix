# TERMCAP(5)

## NAME

termcap - descriptions of terminals

## SYNOPSIS

    /etc/termcap

    name|alias|...|long name:\
            :cap:cap#N:cap=STRING:...

## DESCRIPTION

/etc/termcap says what each kind of terminal can do and which escape
sequences do it, for the programs that use termcap(3): deco(1),
screen(1). An entry starts at the beginning of a line with its names,
separated by `|`, then the capabilities, separated by `:`; a backslash
at the end of a line continues the entry on the next, which starts
with white space. Lines starting with `#` are comments.

A capability has a two-character name and is one of:

- a flag: `am` (the terminal wraps at the margin);
- a number: `co#80` (columns), `li#24` (lines);
- a string: `cl=\E[H\E[2J` (clear the screen), with `\E` for Escape,
  `^X` for a control character, `\n \r \t \b \f \s`, octal `\NNN`, and
  in `cm` (cursor motion) the `%` forms of tgoto (termcap(3)).

`name@` cancels a capability; `tc=name` (last in an entry) adds the
entries of another terminal.

trinix has entries for xterm (also xterm-256color, xterm-color), vt100,
ansi and dumb. init(8) sets TERM=xterm: the console passes escape
sequences to the host's terminal, which is a terminal window.

## ENVIRONMENT

- **TERM**: the terminal's name, the entry to use.
- **TERMCAP**: another file to read, or (not starting with `/`) the
  entry itself.

## FILES

- /etc/termcap

## STANDARDS

Not in POSIX; the BSD format. There is no terminfo database.

## SEE ALSO

termcap(3), tty(4), deco(1), screen(1)
