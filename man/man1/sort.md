# SORT(1)

## NAME

sort - sort lines of text

## SYNOPSIS

    sort [-bdfinru] [-t SEP] [-k KEY]... [-o OUTPUT] [FILE...]
    sort -c | -C [-bdfinru] [-t SEP] [-k KEY]... [FILE...]

## DESCRIPTION

**sort** reads all the lines of the FILEs (the standard input when
there is none, or for a FILE `-`) and writes them in order to the
standard output.

Lines are compared by their keys, in the order the -k options give
them; lines whose keys are all equal are compared as whole lines. With
no -k the whole line is the key. Plain comparison is by the value of
each character in turn, with no regard to language: on trivm by code
point, on riscv64 by byte, which for UTF-8 is the same order. So
upper-case letters come before lower-case ones, and digits before
both.

A line is divided into fields. Without -t a field is a run of
characters other than blanks (space and tab) together with the blanks
before it; with -t SEP fields are separated by SEP, which is part of
neither.

**sort** holds all its input in memory.

## OPTIONS

- **-k** *KEY*: a key, written `F[.C][MODS][,F[.C][MODS]]`: it starts
  at character C (default 1) of field F; it ends at character C of the
  field the second part names, or at the end of that field when that
  part has no C, or at the end of the line when there is no second
  part. Fields and
  characters count from 1. MODS are letters among `bdfinr`, which
  apply to this key alone; a `b` in the first part skips blanks at the
  start, in the second at the end.
- **-b**: ignore the blanks at the start of each key (for the -k keys
  that come after it).
- **-d**: compare only blanks, letters and digits.
- **-f**: compare letters without regard to case.
- **-i**: compare only printable characters.
- **-n**: compare as numbers: leading blanks, a sign, digits, a decimal
  point and an exponent are read; a key that does not start with a
  number is 0.
- **-r**: reverse the order.
- **-u**: write only one of each run of lines whose keys are equal; with -c, also report two equal lines as out of order.
- **-t** *SEP*: the field separator, one or more characters; backslash
  escapes such as `\t` are understood.
- **-o** *OUTPUT*: write to OUTPUT instead of the standard output. It
  is opened only after all input is read, so it may be one of the
  FILEs.
- **-c**: check that the input is sorted instead of sorting; report
  the first line out of order on the standard error.
- **-C**: as -c, but report nothing.
- **-m**: accepted and ignored: the FILEs are sorted together anyway,
  which also merges them.

The options -b, -d, -f, -i, -n and -r given before a -k apply to the
keys that follow; given with no -k at all, they apply to the whole
line (all but -b).

## EXIT STATUS

0 on success, or with -c and -C when the input is in order; 1 with -c
and -C when it is not; 2 on an error (a FILE that cannot be read, a
bad key).

## EXAMPLES

    sort names
    sort -u words > uniq
    sort -n -r sizes             # largest first
    sort -t: -k3n /etc/passwd    # by user ID
    sort -k2,2 -k1,1 table       # by the second column, then the first
    du -s * | sort -n

## STANDARDS

POSIX sort, without locale ordering (the C order always applies) and
with -m doing a full sort. -t may be longer than one character, an
addition. A -k key takes the options -b, -d, -f, -i, -n and -r that
stand before it on the command line, not those after it (where POSIX
applies them to every key without modifiers of its own); an -r after
the last -k reverses only the comparison of whole lines. An unreadable FILE ends sort at once with status 2, without
output.

## SEE ALSO

uniq(1), comm(1), join(1), tsort(1)
