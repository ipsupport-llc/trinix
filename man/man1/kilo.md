# KILO(1)

## NAME

kilo - a small text editor

## SYNOPSIS

    kilo FILE

## DESCRIPTION

**kilo** is antirez's editor of about a thousand lines: it opens FILE
(a new one if there is none) on the whole terminal, with a status line
and a message line at the bottom. Typing inserts text; there are no
modes. C files get their keywords, strings, numbers and comments
colored.

## KEYS

- **Ctrl-S**: save the file.
- **Ctrl-Q**: quit; with unsaved changes it asks for Ctrl-Q three
  more times.
- **Ctrl-F**: find: type the text, the arrows go to the next or the
  previous match, Enter stays there, Esc goes back.
- arrows, **Page Up**, **Page Down**: move the cursor.
- **Backspace**, **Ctrl-H**, **Delete**: delete the character before
  the cursor.
- **Ctrl-L**: draw the screen again.

## EXIT STATUS

0, or 1 when FILE cannot be read.

## STANDARDS

Not in POSIX. kilo is a package on trinix (pkg(8)), installed on a new
disk; its program is /pkg/bin/kilo. There is no undo and no copy and
paste. Upstream: https://github.com/antirez/kilo, BSD-2-Clause.

## SEE ALSO

vi(1), deco(1)
