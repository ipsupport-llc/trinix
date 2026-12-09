# ED(1)

## NAME

ed - the line editor

## SYNOPSIS

    ed [-s] [-p PROMPT] [FILE]

## DESCRIPTION

**ed** edits a text file a line at a time, by commands read from the
standard input. It works on a copy of the file, the buffer, kept in a
scratch file in TMPDIR, and changes the file itself only when told to
write it. With FILE, ed reads it into the buffer, prints its size and
remembers its name for later reads and writes.

A command is one letter, mostly with addresses before it saying which
lines it acts on, and sometimes with a parameter after it. Commands
that take text (a, i, c) read lines after the command until a line
that holds a single dot. On an error ed prints `?`; the h command tells
why. At the end of the input ed quits, without asking about unsaved
changes.

### Addresses

ed keeps a current line, normally the last line a command touched.

- `.`: the current line.
- `$`: the last line.
- *N*: line N; 0 is the place before the first line, for a, r and the
  target of m and t.
- `'`*x*: the line marked x with k.
- `/`*RE*`/`: the next line that matches RE, searching forward and
  going round from the end to the start. `//` repeats the last RE.
- `?`*RE*`?`: the same, searching backward.
- An address followed by `+`*N* or `-`*N* (`^`*N*) is N lines after or
  before it; `+` or `-` alone is one line, and an address may start
  with them, from the current line.
- Two addresses separated by `,` are a range; separated by `;`, the
  first becomes the current line before the second is read.
- `,` alone is the whole buffer (1,$); `;` alone is .,$.

### Regular expressions

The REs are POSIX basic regular expressions. In s, g and v the
delimiter may be any printable character other than a space instead
of `/`.

## COMMANDS

The addresses in front show the defaults; (.) is the current line,
(.,.) a range of lines defaulting to the current line, (1,$) the
whole buffer. Most commands that change or print lines may be
followed by `p`, `l` or `n` to print the current line afterwards.

- (.)**a**: append text after the line.
- (.)**i**: insert text before the line.
- (.,.)**c**: change the lines to the text typed.
- (.,.)**d**: delete the lines.
- (.,.+1)**j**: join the lines into one.
- (.,.)**m***A*: move the lines after line A.
- (.,.)**t***A*: copy the lines after line A.
- (.,.)**s**/*RE*/*REPLACEMENT*/[*FLAGS*]: replace the first match of
  RE on each line. In REPLACEMENT `&` is the matched text and `\1` to
  `\9` the parts inside `\(` `\)`; a REPLACEMENT of just `%` is the last
  one used. FLAGS: `g` to replace every match, a digit N from 1 to 9
  to replace the Nth (0 is as `g`), and `p`, `l` or `n` to print. Without the last delimiter
  the line is printed.
- (.,.)**p**: print the lines.
- (.,.)**n**: print them with their numbers and a tab.
- (.,.)**l**: print them unambiguously: tabs as `\t`, backspaces as
  `\b`, `\` as `\\`, `$` as `\$`, other unprintable characters as
  `\x` and a hexadecimal code, and a `$` at each line's end.
- (.)**z**[*N*]: print N lines from the line on (a screen: LINES less
  one, or 23).
- ($)**=**: print the line number of the address.
- (.)**k***x*: mark the line with the lower-case letter x.
- (1,$)**g**/*RE*/*COMMANDS*: run COMMANDS on every line that matches
  RE, with that line as the current one. Several commands are put on
  several lines, each but the last ending in `\`.
- (1,$)**v**/*RE*/*COMMANDS*: the same for the lines that do not match.
- (1,$)**G**/*RE*/: for each line that matches, print it and read
  commands for it from the input, up to an empty line; `&` repeats
  the last command typed.
- (1,$)**V**/*RE*/: G for the lines that do not match.
- **u**: undo the last command that changed the buffer.
- **e** [*FILE*]: edit FILE (by default the remembered one) in place of
  the buffer; refused once when there are unsaved changes.
- **E** [*FILE*]: e without the question.
- **f** [*FILE*]: remember FILE as the name; without it, print the name.
- ($)**r** [*FILE*]: read FILE in after the line and print its size.
- (1,$)**w** [*FILE*]: write the lines to FILE (by default the
  remembered one) and print the size written.
- (1,$)**W** [*FILE*]: append the lines to FILE.
- **x** [*FILE*]: write the whole buffer and quit.
- **X** [*FILE*]: append the whole buffer to FILE and quit.
- **q**: quit; refused once when there are unsaved changes.
- **Q**: quit without the question.
- **!***COMMAND*: run COMMAND with sh, then print `!`; a `%` in it is
  the remembered file name and `!!` repeats the last command.
- **h**: print why the last `?` came.
- **H**: print the reason with every `?` from now on (H again stops).
- **P**: show the prompt, `*` or the one -p gave, or stop showing it.
- (.+1) newline alone: print the line after the current one.

A FILE starting with `!` is a command: r reads its output and w writes
the lines to its input.

## OPTIONS

- **-p** *PROMPT*: show PROMPT when ed waits for a command.
- **-s**: do not print the sizes read and written, nor the `!` after
  a shell command (for scripts).

## EXIT STATUS

0, or 1 when there was an error during the session, the input could
not be read or the session ended by a hangup.

## ENVIRONMENT

- **TMPDIR**: where the scratch file is made (/tmp by default).
- **LINES**: the screen's height, for z.

## FILES

- `/tmp/ed.XXXXXX`: the scratch file, removed on quitting.

## EXAMPLES

    ed notes.txt
    ,n                     print every line with its number
    /TODO/s//DONE/         change the next TODO
    g/^#/d                 delete the comment lines
    w
    q

    printf '%s\n' ',s/old/new/g' w q | ed -s file.txt

## STANDARDS

POSIX ed; W, x, X and z are extensions. l prints unprintable
characters in hexadecimal, not in octal. On a hangup ed quits with
status 1, and unsaved changes are lost: it writes the buffer to
ed.hup only when nothing in it is unsaved.

On trivm sizes are counted in trytes, one per character.

## SEE ALSO

vi(1), sed(1), grep(1), sh(1)
