# TERMCAP(3)

## NAME

termcap, tgetent, tgetnum, tgetflag, tgetstr, tgoto, tputs - terminal capabilities

## SYNOPSIS

    #include <termcap.h>

    extern char PC, *BC, *UP;
    extern short ospeed;

    int tgetent(char *bp, char *name);
    int tgetnum(char *id);
    int tgetflag(char *id);
    char *tgetstr(char *id, char **area);
    char *tgoto(char *cm, int col, int row);
    int tputs(char *str, int affcnt, int (*outc)(int));

## DESCRIPTION

The classic termcap interface: a program asks what the terminal named
by TERM can do and which sequences do it.

- **tgetent** loads the entry of the terminal name (from TERMCAP, else
  /etc/termcap; `tc=name` goes on with another entry). It copies up to
  1023 characters of it into bp when bp is not null, sets PC, BC and UP
  from the pc, bc and up capabilities, and returns 1; 0 when there is
  no such entry, -1 when the file cannot be read.
- **tgetnum** returns the numeric capability id (`co#80`), or -1.
- **tgetflag** returns 1 if the boolean capability id is there, else 0.
- **tgetstr** returns the string capability id with its escapes
  decoded (`\E`, `\n`, `\r`, `\t`, `\b`, `\f`, `\s`, octal `\NNN`,
  `^X`), copied to *area (which then points past it) or, when area is
  null, to a buffer of its own that is reused; 0 if there is none. A
  capability followed by `@` is cancelled.
- **tgoto** fills the cursor-motion string cm (the cm capability) with
  the column and row: `%d %2 %3 %. %+c %>xy %r %i %%`, row first; it
  returns a static buffer, or "OOPS" for a bad string.
- **tputs** writes str through outc a character at a time, without the
  padding (leading digits and `$<...>`): there is no delay to make.
  ospeed is not used.

## ENVIRONMENT

- **TERMCAP**: a file to read entries from, or, when it does not start
  with `/`, the entry itself.

## FILES

- /etc/termcap: the entries trinix has (termcap(5)).

## STANDARDS

termcap is not in POSIX; this is the BSD interface. `tc=` must come
last in an entry: what follows it is replaced by the other entry. There is no terminfo and no curses: deco(1)
and screen(1) use these functions.

## SEE ALSO

termcap(5), deco(1), screen(1), tty(4)
