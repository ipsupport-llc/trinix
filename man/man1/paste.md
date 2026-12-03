# PASTE(1)

## NAME

paste - join the lines of files side by side

## SYNOPSIS

    paste [-s] [-d LIST] FILE...

## DESCRIPTION

**paste** writes the first lines of all FILEs as one line, then the
second lines, and so on, putting a tab between the parts. A FILE that
has run out of lines adds an empty part while the others go on. A FILE
`-` is the standard input; given more than once, it gives its lines in
turn to each place it stands in.

With **-s** each FILE in turn has all its lines joined into one line.

## OPTIONS

- **-d** *LIST*: use the characters of LIST as the separators instead
  of a tab, one after another, starting again from the first when
  they are used up (for each output line without -s; within each file
  with -s). Backslash escapes are understood: `\n` newline, `\t` tab,
  `\\` backslash, `\0` no separator at all.
- **-s**: join the lines of each file into one line instead of joining
  the files.

## EXIT STATUS

0 on success, 1 when a write failed. A FILE that cannot be opened
stops **paste** at once with status 1.

## EXAMPLES

    paste names numbers          # two columns
    paste -s -d, list            # one line, separated by commas
    ls | paste - - -             # three names on a line
    paste -d'\0' left right      # no separator

## STANDARDS

POSIX paste. A separator is one character: on trivm one char (a code
point), on riscv64 one UTF-8 character.

## SEE ALSO

cut(1), join(1), cols(1)
