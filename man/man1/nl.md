# NL(1)

## NAME

nl - number the lines of a file

## SYNOPSIS

    nl [-p] [-b TYPE] [-f TYPE] [-h TYPE] [-d DELIM] [-i INCR] [-l NUM]
       [-n FORMAT] [-s SEP] [-v START] [-w WIDTH] [FILE]

## DESCRIPTION

**nl** copies FILE (or the standard input, when FILE is missing or
`-`) to the standard output with line numbers in front of some of its
lines. Each numbered line starts with the number, WIDTH columns wide,
then SEP (a tab), then the line; a line that is not numbered is copied
as it is.

The input is read as logical pages, each with a header, a body and a
footer. A line holding only the delimiter `\:` three times starts a
header, twice a body, once a footer; these lines themselves are left
out of the output. Numbering starts again at START on each new page. Input with no
such lines is all body.

What is numbered in each part is chosen by a TYPE:

- `a`: every line;
- `t`: every line that is not empty;
- `n`: no line;
- `pRE`: the lines that match the basic regular expression RE.

By default the body is `t`, the header and footer `n`.

## OPTIONS

- **-b** *TYPE*: which body lines are numbered.
- **-h** *TYPE*: which header lines are numbered.
- **-f** *TYPE*: which footer lines are numbered.
- **-d** *DELIM*: the delimiter of the page sections instead of `\:`;
  a single character is taken with `:` after it.
- **-i** *INCR*: add INCR to the number for each numbered line
  (default 1).
- **-l** *NUM*: with type `a`, number only each NUM-th of a run of
  empty lines (default 1, every one).
- **-n** *FORMAT*: how the number is written: `rn` right-aligned
  (the default), `ln` left-aligned, `rz` right-aligned with leading
  zeros.
- **-p**: do not start the numbers again on a new page.
- **-s** *SEP*: put SEP between the number and the line instead of a
  tab; backslash escapes such as `\t` are understood.
- **-v** *START*: the first number (default 1).
- **-w** *WIDTH*: the width of the number (default 6).

## EXIT STATUS

0 on success, 1 when FILE could not be read or a write failed.

## EXAMPLES

    nl -ba prog.c          # number every line, empty ones too
    nl -s ': ' -w 3 notes
    nl -bp'^#' script      # number only the comment lines

## STANDARDS

POSIX nl, except that the lines that divide the logical pages are
dropped where POSIX writes an empty line for each. The regular
expressions of type `p` are those of grep(1) without -E.

## SEE ALSO

cat(1), grep(1), sed(1)
