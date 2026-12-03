# MORE(1)

## NAME

more, less - page through text on a terminal

## SYNOPSIS

    more [FILE...]
    less [-NSi] [+N | +/TEXT] [FILE...]

## DESCRIPTION

**more** shows each FILE, or standard input when there is none, a
screen at a time on the terminal's alternate screen, and waits for a
key. The last line of the screen is a status line in reverse video:
the file's name (`stdin` for standard input), how far into it the
screen is in percent (for a regular file), `(END)` at the end, and
messages. It reads its keys from /dev/tty, so it pages piped input
too. Neither program quits at the end of the text: **q** quits.

Long lines wrap at the window's width. Tabs become spaces to the next
multiple of 8; control characters are shown as `^X`; code points that
could move the cursor or reorder the text (zero-width characters,
direction marks, the byte order mark) are shown dim as `<U+XXXX>`, as
is a negative tryte on trivm (`<U-XXXX>`). Input is read only as far
as the screen needs, so paging the start of a long pipe is quick, and
moving back works on a pipe as well.

The same program installed as **less** (the name it is called by
decides) adds options, the cursor keys, backward search, matches shown
in reverse video, sideways scrolling and following a growing file.

When standard output is not a terminal, both copy the files, or
standard input, to it unchanged. With no FILE and a terminal on
standard input there is nothing to page: they print their usage and
exit.

A FILE named `-` is standard input. A directory, or a file that cannot
be opened, is reported and skipped.

## OPTIONS

These are for less; more takes none.

- **-N**: number the lines (six columns at the left).
- **-S**: do not wrap long lines but cut them at the window's edge;
  Left and Right then scroll sideways by eight columns.
- **-i**: searches ignore case (of the letters A to Z).
- **+N**: start at line N.
- **+/TEXT**: start at the first line holding TEXT.

## KEYS

### more

- **Space**, **f**: the next page.
- **Enter**, **j**: one line on.
- **b**, **k**: the page before.
- **g**, **G**: the start, the end.
- **/** *TEXT* **Enter**: search forward for TEXT from the top of the
  screen; the line with the match becomes the top line.
- **n**: the next match.
- **:n**, **:p**: the next or the previous FILE.
- **h**: a screen of these keys.
- **q**, **Ctrl-C**: quit.

### less

The keys of more, except that **k** goes back one line, and:

- **Page Down**, **Page Up**, **Down**, **Up**, **Home**, **End**: as
  Space, b, j, k, g and G.
- **?** *TEXT* **Enter**: search backward.
- **N**: the next match the other way.
- **Left**, **Right**: scroll sideways (with -S).
- **F**: follow: show the end of the text and keep it on screen as it
  grows, as tail -f does; any key but q stops following, q quits.

The text typed after / or ? is plain text, not a pattern: what is
searched is the text as shown (tabs as spaces, `^X` for a control
character). An empty TEXT searches for the last one again. Esc
cancels.

## EXIT STATUS

0; 1 when a FILE could not be opened or read, or with no FILE and a
terminal on standard input; 2 for an unknown option.

## FILES

- `/dev/tty`: where the keys come from.

## EXAMPLES

    more /etc/rc.conf
    ls -l /bin | more
    less -N +120 /usr/share/doc/reference/OS.md
    less +/authentication /var/log/messages
    less /var/log/httpd.log     # then F to watch it grow

## STANDARDS

POSIX's more has the options -c, -e, -i, -n, -p, -s, -t and -u, tags
and many more commands (counts, marks, regular expression search,
editing the file); this more has the core keys only and no options. It
does not quit at the end of the text. This less is not GNU less: it
has the options and keys above and no others, and no LESS or
LESSOPEN environment. Text is shown a character at a time. On trivm a
character is a code point and any text shows as it should. On riscv64
a character is a byte, and the bytes 128 to 159 count as control
characters: a UTF-8 character with such a byte in it (many outside
ASCII, Ä and half of the Cyrillic letters among them) shows broken, a
`^X` pair in place of that byte.

## SEE ALSO

mdv(1), man(1), tail(1), cat(1), tty(4)
