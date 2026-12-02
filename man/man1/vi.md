# VI(1)

## NAME

vi - the screen text editor (neatvi)

## SYNOPSIS

    vi [-e | -v] [-s] [FILE...]

## DESCRIPTION

**vi** is Ali Gholami Rudi's neatvi: the vi editor and its line editor
ex in one program. It edits FILE on the whole terminal; several FILEs
are a list to go through with :n. It knows Unicode, highlights the
syntax of C, shell, Python, Go, troff, TeX and Makefiles, and
can split the screen into two windows.

vi has modes. It starts in normal mode, where keys are commands: they
move the cursor and change text. Commands such as i, a and o enter
insert mode, where typing goes into the text until **Esc**. A colon
opens a line at the bottom for an ex command (:w to write, :q to
quit), ended with Enter.

Most commands take a count first (`3dd` deletes three lines) and a
register (`"a`) to yank into or put from. An operator (d, c, y, <, >,
!, gu, gU, g~) takes a motion: `dw` deletes a word, `c$` changes to
the end of the line, a doubled operator (`dd`, `yy`) works on lines.

At the start vi runs the ex commands in the EXINIT variable or, when
it is not set, those in ~/.neatvi: `:set` options, key maps and
highlighting colors.

## COMMANDS

### Moving

- **h**, **j**, **k**, **l** and the arrows: left, down, up, right.
- **w**, **b**, **e** (**W**, **B**, **E**): the next word, the word
  before, the end of the word (words between blanks).
- **0**, **^**, **$**: the start of the line, its first non-blank, its
  end. **|**: column N.
- **G**: the last line, or line N with a count. **H**, **M**, **L**:
  the top, middle, bottom of the screen.
- **f**, **F**, **t**, **T** *C*: to the next or previous C on the
  line (t and T stop before it); **;** and **,** repeat.
- **{**, **}**: paragraphs. **%**: the matching bracket.
- **/**, **?** *PATTERN*: search forward, backward (a regular
  expression); **n**, **N** repeat. **Ctrl-A**: search for the word
  under the cursor.
- **m** *X*: set mark X; **'** *X* and **`** *X* go to it.
- **Ctrl-F**, **Ctrl-B**, **Ctrl-D**, **Ctrl-U**, **Ctrl-E**,
  **Ctrl-Y**: scroll by pages, half pages, lines. **z** followed by
  Enter, **.** or **-**: put the line at the top, middle or bottom.
- **Home**, **End**, **Page Up**, **Page Down**: as 0, $, Ctrl-B and
  Ctrl-F.

### Changing

- **i**, **a**, **I**, **A**: insert before or after the cursor, at the
  start or the end of the line. **o**, **O**: open a line below or
  above.
- **x**, **X**, **Delete**: delete the character under or before the
  cursor. **D**, **C**: delete or change to the end of the line.
- **d**, **c**, **y** with a motion; **dd**, **cc**, **yy** (**Y**):
  delete, change, yank lines.
- **p**, **P**: put after or before the cursor.
- **r** *C*: replace a character. **s**, **S**: substitute a character,
  the line. **~**: switch case. **J**: join lines.
- **>**, **<** with a motion: shift lines.
- **u**: undo; **Ctrl-R**: redo; **.**: repeat the last change.
- In insert mode: **Ctrl-W** deletes a word, **Ctrl-U** the line,
  **Ctrl-T** and **Ctrl-D** indent and unindent, **Ctrl-R** *X*
  inserts register X, **Ctrl-P** the default register.

### ex commands

- `:w [FILE]`, `:q`, `:q!`, `:wq`, `:x`, `ZZ`: write, quit, quit
  without writing, write and quit.
- `:e FILE`, `:e!`: edit FILE; read the file again as it is on disk.
  **Ctrl-^**: back to the file before.
- `:n`, `:prev`: the next, the previous FILE of the list.
- `:r FILE`: read FILE in below the line.
- `:[RANGE]s/PATTERN/TEXT/[g]`: substitute; `:g/PATTERN/COMMAND`: run
  COMMAND on the lines that match.
- `:[RANGE]d`, `:y`, `:pu`: delete, yank, put lines.
- `:!COMMAND`: run a shell command (the file must be written first);
  `:RANGE!COMMAND` filters the lines through it.
- `:set OPTION`, `:set noOPTION`, `:set OPTION=N`, one option each:
  ai (autoindent), aw (autowrite), ic (ignorecase), ts (tabstop), hl
  (highlight), ru (ruler) and others.
- `:b [N]`: list the open buffers, or switch to one.
- Commands are separated by `|`.
- **Ctrl-W s**, **Ctrl-W j**, **Ctrl-W o**, **Ctrl-W c**: split the
  window, go to the other, keep only this one, close this one.

## OPTIONS

- **-e**: start in ex, the line editor, instead of the screen.
- **-v**: start on the screen (the default).
- **-s**: accepted and ignored.
- **-h**: print the options.

## EXIT STATUS

0; 1 for an unknown option.

## ENVIRONMENT

- **EXINIT**: ex commands to run at the start, instead of ~/.neatvi.
- **HOME**: where ~/.neatvi is.
- **LINES**, **COLUMNS**: the size of the screen, when set (otherwise
  the terminal's).
- **TAGPATH**: the tags file for :tag (./tags by default).

## FILES

- `~/.neatvi`: ex commands run at the start.

## EXAMPLES

    vi notes.txt
    vi -e notes.txt
    EXINIT='set ai|set ts=4' vi prog.c

## STANDARDS

POSIX describes vi and ex; neatvi has the common commands of both, not
all of them (no :map of whole command strings, no :ab, no visual
mode), and adds its own: syntax highlighting, windows, buffers,
keymaps for other scripts, right-to-left text, case operators,
registers piped through commands. Its options are its own set.

On trivm a character in memory is a whole code point (a tryte), so
vi edits Unicode text a character at a time; on riscv64 it edits
UTF-8. trinix's build maps the cursor keys to the vi commands they
stand for (in insert mode an arrow ends the insert, then moves), and
:rk, which talks to a Unix-domain socket, does nothing. Upstream:
https://github.com/aligrudi/neatvi, under the ISC license.

## SEE ALSO

ed(1), kilo(1), deco(1), sh(1)
