# CUT(1)

## NAME

cut - print selected parts of lines

## SYNOPSIS

    cut -b LIST [-n] [FILE...]
    cut -c LIST [FILE...]
    cut -f LIST [-d DELIM] [-s] [FILE...]

## DESCRIPTION

**cut** prints part of each line of each FILE (or of the standard
input): the bytes, the characters or the fields that LIST names.

LIST is a list of positions, counted from 1, separated by commas or
blanks: `N` is one position, `N-M` the positions from N to M, `N-`
from N to the end of the line and `-M` from the start to M. The parts
are printed in the order they have in the line, each once, however
LIST orders or repeats them.

## OPTIONS

- **-b** *LIST*: select bytes.
- **-c** *LIST*: select characters.
- **-f** *LIST*: select fields, separated by tabs or by DELIM. The
  delimiters between the selected fields are printed as well. A line
  without a delimiter is printed whole.
- **-d** *DELIM*: the field delimiter, instead of a tab. It may be
  several characters long and may contain escapes such as `\t`.
- **-n**: with -b, do not split a character: a range is shortened to
  end before a character it would cut in two.
- **-s**: with -f, leave out the lines that have no delimiter.

## EXIT STATUS

0, or 1 when a file could not be read or LIST is wrong.

## EXAMPLES

    cut -d: -f1 /etc/passwd          # the user names
    cut -d: -f1,6 /etc/passwd        # names and home directories
    cut -c1-20 notes.txt             # the first 20 characters of each line
    ps | cut -c1-40

## STANDARDS

POSIX cut; a DELIM of more than one character and its escapes are
extensions. On trivm a byte is a tryte, which holds a whole
character: -b selects characters there.

## SEE ALSO

paste(1), join(1), sed(1), grep(1)
