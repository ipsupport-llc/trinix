# SED(1)

## NAME

sed - stream editor

## SYNOPSIS

    sed [-nE] SCRIPT [FILE...]
    sed [-nE] -e SCRIPT [-e SCRIPT]... [-f SCRIPTFILE]... [FILE...]
    sed [-nE] -f SCRIPTFILE [-f SCRIPTFILE]... [-e SCRIPT]... [FILE...]

## DESCRIPTION

**sed** reads the FILEs (the standard input when there is none, or for
a FILE `-`) as one stream of lines and edits it by a script of
commands, writing the result to the standard output. A FILE that
cannot be opened is reported and skipped.

The script is the first argument, or the -e and -f arguments put
together in their order, each -e string and each line of a -f file
being one or more lines of script. If the script's first line is `#n`,
it is as if -n were given.

For each input line **sed** puts the line, without its newline, in the
*pattern space* and runs the script's commands in turn on it. At the
end of the script it writes the pattern space and a newline (unless -n
is given), then starts again with the next line. A second buffer, the
*hold space*, keeps text between lines; it starts empty.

The last line of the input always comes out with a newline, whether it
had one or not.

## OPTIONS

- **-n**: do not write the pattern space at the end of each cycle;
  only `p`, `P`, `l` and the like write.
- **-E**, **-r**: the regular expressions are extended ones (as with
  grep -E) instead of basic ones.
- **-e** *SCRIPT*: add SCRIPT to the script.
- **-f** *SCRIPTFILE*: add the lines of SCRIPTFILE to the script.

## ADDRESSES

A command may have no address (it runs on every line), one, or two
separated by a comma, and then `!` to run it on the lines the address
does not select. Blanks may stand before a command and between `!`s.

- *N*: the line numbered N, counting across all FILEs.
- `$`: the last line of the input.
- `/RE/`: each line that matches the regular expression RE. Another
  delimiter can be chosen as `\cREc`. In RE, `\n` matches a newline in
  the pattern space and `\c` the delimiter itself. An empty RE (`//`)
  is the regular expression last used.

With two addresses, the command runs from a line that matches the
first through the next line that matches the second (the second is
not tried on the line the first matched; when it is a line number not
past that line, only one line is selected). Then a new match of the
first is looked for.

## COMMANDS

Commands are separated by newlines or `;`. Text after `#` is a
comment. A *TEXT* argument is written as `a\`, a newline and lines of
text, each ending in `\` but the last; `aTEXT` on one line is also
taken. In TEXT a backslash makes the character after it plain.

Commands that take at most one address:

- **=**: write the line number and a newline.
- **a** *TEXT*: write TEXT at the end of the cycle (or before the next
  line is read).
- **i** *TEXT*: write TEXT now.
- **q**: write the pattern space (unless -n), then the pending `a` and
  `r` text, and stop.
- **r** *FILE*: write the contents of FILE at the end of the cycle; a
  FILE that cannot be read writes nothing.

Commands that take up to two addresses:

- **{** ... **}**: run the commands inside on the selected lines.
- **b** [*LABEL*]: go to the `:` LABEL, or to the end of the script.
- **c** *TEXT*: delete the pattern space and start the next cycle;
  write TEXT in its place, once at the end of a range of two
  addresses, else for each line.
- **d**: delete the pattern space and start the next cycle.
- **D**: delete the pattern space through its first newline and start
  the next cycle without reading a line; with no newline, as `d`.
- **g**: replace the pattern space with the hold space.
- **G**: add a newline and the hold space to the pattern space.
- **h**: replace the hold space with the pattern space.
- **H**: add a newline and the pattern space to the hold space.
- **l**: write the pattern space in a form that shows its invisible
  characters: `\\`, `\a`, `\b`, `\f`, `\r`, `\t`, `\v`, bytes that
  are no valid UTF-8 as `\NNN` in octal, and `$` at the end.
- **n**: write the pattern space (unless -n) and replace it with the
  next line; with no next line, stop.
- **N**: add a newline and the next line to the pattern space; with no
  next line, stop without writing the pattern space.
- **p**: write the pattern space.
- **P**: write the pattern space through its first newline.
- **s/RE/REPLACEMENT/FLAGS**: replace text that matches RE (see
  below).
- **t** [*LABEL*]: go to LABEL (or the end of the script) if an `s`
  has made a change since the last line was read or the last `t`.
- **w** *FILE*: add the pattern space to FILE. FILE is made empty when
  sed starts.
- **x**: exchange the pattern space and the hold space.
- **y/SET1/SET2/**: replace each character of SET1 by the character
  at the same place in SET2 (the two must be of the same length);
  `\n` is a newline.

Without an address:

- **:** *LABEL*: a place for `b` and `t` to go to.

A LABEL or a FILE name runs to the end of the line, or to the first
`;` or `}`.

### The s command

Any character but a backslash or a newline may stand for the `/`. In
REPLACEMENT, `&` is the text that matched, `\1` to `\9` the text the
first to ninth `\(...\)` group matched (`(...)` with -E), `\n` a
newline, and a backslash before any other character makes it plain;
a backslash at the end of a line puts a newline in REPLACEMENT and
goes on with the next line of the script. FLAGS:

- **g**: replace every match, not only the first.
- *N*: replace only the N-th match.
- **p**: write the pattern space if a replacement was made.
- **w** *FILE*: add the pattern space to FILE if a replacement was
  made (the last flag).

## EXIT STATUS

0 on success; 1 when an input FILE could not be opened, the script
was wrong (with a message naming the script line), or a write failed.

## EXAMPLES

    sed 's/colour/color/g' old > new
    sed -n '/^Subject:/p' mail
    sed '1,/^$/d' message           # drop the header up to the empty line
    sed -n '$=' file                # count the lines
    sed -E 's/([a-z]+) ([a-z]+)/\2 \1/' pairs
    sed '/^#/d; s/[[:space:]]*$//' config

## STANDARDS

POSIX sed, with -n, -e and -f; -E and its other name -r, for extended
regular expressions, are as on the BSDs and GNU systems. It also allows `;` and blanks inside `{ }`,
blanks after `!`, a TEXT on the same line as `a`, `c` and `i`, and a
label or file name ended by `;` or `}`.

Missing: in-place editing (-i), the -s and -z options, the `l`
command's line folding and its escapes for other control characters
and for newlines (they are written as they are), and the GNU commands
and addresses (`0,/RE/`, `FIRST~STEP`, `ADDR,+N`, `Q`, `e`, `F`, `z`,
the `I` and `M` flags). An `s` flag letter other than those above is
ignored, not reported.

On trivm a character is one char (a code point), so `y`, `.` in a
regular expression and the like work on whole characters; on riscv64
the script must be valid UTF-8 and characters are UTF-8 sequences.

## SEE ALSO

ed(1), grep(1), tr(1), vi(1)
