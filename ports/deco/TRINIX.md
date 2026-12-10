# deco on trinix

The Demos Commander, a two-panel file manager by Serge Vakulenko.
Upstream: https://github.com/sergev/deco, commit 0792ba3 (2023-11-09),
MIT license (LICENSE.txt). Installed as /bin/deco, with its menu,
profile and help in /usr/share/deco (install.trinix; upstream uses
/usr/lib/deco, but these are data files, not libraries).

It needs termcap: libc has tgetent/tgetstr/tgoto/tputs and
/etc/termcap (xterm, vt100, ansi, dumb). The trinix build also
brought sys/param.h, the full Linux termios set, c_cc handling in the
console (VINTR, VQUIT, VERASE, VKILL, VEOF, VWERASE), getgrent,
getgroups, killpg, POSIX wait status, and basename in its own libc
object (deco defines its own).

Changes to upstream files, marked `__trivm__` (the machine) or
`__trinix__` (the OS: dir.c never lists ".") (or using the macros
below, which keep upstream's meaning elsewhere):

- deco.c (new): the port rules build NAME from NAME.c; it includes
  main.c.
- deco.h: UNIT: sizes are in trytes, not bytes (panel totals, viewer
  headers, help).
- scr.h, scr.c, com.c, choice.c, edit.c, key.c, main.c, view.c:
  upstream assumes 8-bit KOI8 text (printable 0300..0377, `& 0377`).
  A trinix char is a whole codepoint, so CH(), CHMAX, ISC1() and
  ISTEXT() replace those tests; a screen cell keeps a 15-bit codepoint
  with the attributes above it, and meta keys sit above every
  codepoint.
- dir.c: "." is never listed (upstream shows it with hidden files);
  ".." stays, except in /.
- hexview.c: a tryte is shown as three base-27 digits (0-9, A-Q); a
  line holds as many groups of 8 codes as the screen's width allows,
  the characters after them; search takes \xxx tryte codes.
- scr.c, scr.h, key.c, view.c, edit.c, hexview.c, main.c: the viewer,
  the editor and the hex view use the real LINES/COLS and redraw when
  the terminal is resized (SIGWINCH; the kernel signals the console's
  foreground group when the machine's console size changes, as a pty
  does after TIOCSWINSZ). Nothing is drawn past the last column.
- deco.h, main.c (layout), draw.c, cmd.c, dir.c: the panels take the
  screen's width too: a panel is half the screen, the wide window
  (^W) all of it, and after a resize both are laid out again (the
  full-height mode is kept). Columns (ncols, colw) and the file names
  in them grow with the panel; at 80 columns the layout is upstream's
  plus one column for each panel. A wide window that Full or Info
  opened closes again when the view goes back to Brief, Long or Wide.
- draw.c (drawkeys), view.c, edit.c, hexview.c: the function key bar
  is ten slots across the whole width, drawn again after a resize.
- choice.c, ex.c, com.c, menu.c, help.c: dialogs, menus, the history
  and the help window are centred on the real width.
- scr.c: a resize frees the old screen before LINES/COLS change
  (freeing it by the new LINES crashed when the window grew taller).
- deco.h, draw.c, main.c, mh.c, ex.c, cmd.c, dir.c: as mc by default:
  the Columns view (Name | Size | Modify time with a header row; the
  rows per column are HV(d), one less than H), sorted by name, no
  aligned extensions, panels of the whole height (^F halves them); the
  name follows the type character, a link shows @ (~ to a directory).
- main.c, mh.c: Options, cOlors: mc's palette (the default) or deco's;
  the palette numbers are the PC's (1 blue, 3 cyan, 14 yellow). scr.c
  sets the colors before a clear, so the background fills the screen,
  and the cursor bar keeps line-drawing characters (they printed as x).
- com.c: the command line's prompt is sh's PS1, user@host:dir# (~ for
  home, $ for other users).
- Makefile.trinix: deco.c includes main.c, so deco.o depends on it.
- view.c: F3 on a binary file (a NUL, a negative tryte or a control
  character other than tab/newline/return/form feed/escape in the
  first 4096 trytes) opens the hex view; F4 still switches.
- main.c: no author message on stderr (the MIT license asks for the
  copyright lines in the sources, not for a message).
- cmd.c (view): F3 on a `.md` file opens it with /bin/mdv, trinix's
  documentation reader (os/bin/mdv), laid out with its tables.
- key.c: ^N and ^O are not the KOI-7 Cyrillic input switch (input is
  Unicode); main.c: Esc Enter (Alt-Enter) puts the file name into the
  command line, as in mc.
- scr.c, com.c, main.c: the panels live on the alternate screen and
  commands run on the normal one, which keeps their output; ^O shows it
  with a prompt (shellscreen), ^O again brings the panels back, as mc.
- draw.c: a link's status box shows where it leads, "sbin -> /usr/sbin".
- main.c: Backspace is DEL (0177) and ^H alike, whatever the
  terminal's kb says: under screen kb is ^H, while the Mac's Terminal
  sends DEL, and the command line took neither. Delete, Insert,
  Home/End, PgUp/PgDn, the keypad-mode arrows and F1-F10 are known in
  the spellings of xterm, screen, the Linux console and rxvt too, as
  termcap entries (screen's) lack some. key.c: NKEY 200 (the keymap
  had grown past the 100 it held).
- main.c: ^S is a quick search in the panel, as in mc (typed letters
  move to the first name starting with them, ^S the next one).
- main.c: Enter on an executable file runs ./NAME (quoted when the
  shell would split or expand the name), not NAME: PATH has no ".", so
  the bare name ran a program of that name from PATH, or none.
