# MDV(1)

## NAME

mdv - read Markdown documents laid out for the terminal

## SYNOPSIS

    mdv [-w WIDTH] FILE...

## DESCRIPTION

**mdv** shows documents written in Markdown, the format of trinix's
handbook, reference and manual, laid out for the window and paged.
man(1) shows its pages with it, and deco(1) opens `.md` files with it.

When standard input and standard output are both a terminal, mdv
switches to the terminal's alternate screen and shows the first FILE,
laid out for the window's width (at most 100 columns: longer lines are
hard to read), with a status line at the bottom: the file's name and
how far into it the screen is, in percent. When the window changes
size the text is laid out again at the next key. A FILE that cannot be
read is skipped.

Otherwise mdv lays each FILE out WIDTH columns wide (80 by default)
and prints it as plain text, without colors, one file after another:
`mdv x.md | grep word` searches the text as it is shown. A FILE named
`-` is standard input.

What it lays out:

- headings: levels 1 and 2 bold and colored, level 1 underlined with
  a double line, the others bold;
- paragraphs and list items (`-`, `*`, `+` or `1.`) wrapped at the
  width, list items with a hanging indent and nested by their
  indentation;
- code blocks, indented by four spaces or fenced with three
  backquotes, kept as they are and cut into rows of the width; in an
  indented block, a `#` after two spaces starts a dim comment;
- tables, a row of cells over a `|---|` line, drawn with box-drawing
  lines; columns too wide for the window give way and wrap;
- quotes (`>`) and rules (`---`);
- in text: **bold**, *emphasis* (`*` or `_`), `code`, links
  `[text](target)` (text underlined, an http target shown after it),
  and a backslash before a character that would be a mark.

## KEYS

- **Space**, **f**, **Ctrl-F**, **Page Down**: the next page.
- **b**, **Ctrl-B**, **Page Up**: the page before.
- **Enter**, **j**, **Ctrl-N**, **Down**: one line on.
- **k**, **Ctrl-P**, **Up**: one line back.
- **g**, **<**, **Home**: the start.
- **G**, **>**, **End**: the end.
- **/** *TEXT* **Enter**: search on from the line below the top for
  TEXT, as laid out (case counts); Esc cancels.
- **n**: the next match.
- **:n**, **:p**: the next or the previous FILE; **:q** quits.
- **h**, **?**: a screen of these keys; any key leaves it.
- **q**: quit.

## OPTIONS

- **-w** *WIDTH*: the width of the printed text when the output is not
  shown on a terminal. It must come before the files.

## EXIT STATUS

0; 1 when a FILE could not be read while printing; 2 without a FILE.

## EXAMPLES

    mdv /usr/share/doc/handbook/README.md
    mdv -w 72 notes.md > notes.txt
    mdv /usr/share/doc/reference/NET.md | grep -i route

## STANDARDS

Not in POSIX; mdv is trinix's own. It reads the Markdown that trinix's
documents use (CommonMark's common part), not all of CommonMark: no
setext (underlined) headings, no HTML, no reference links. On trivm a
character of the file is a code point; on riscv64 the file is read as
UTF-8.

## SEE ALSO

man(1), more(1), deco(1), man(7)
