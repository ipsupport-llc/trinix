# JOIN(1)

## NAME

join - join the lines of two sorted files on a common field

## SYNOPSIS

    join [-1 FIELD] [-2 FIELD] [-o LIST] [-e STRING] [-a 1|2 | -v 1|2]
         [-t DELIM] FILE1 FILE2

## DESCRIPTION

**join** reads two files sorted on a join field, by default the first
field of each line, and for every pair of lines, one from each file,
with the same join field prints one line: the join field, the other
fields of FILE1's line and the other fields of FILE2's line. Either
name may be `-`, the standard input.

Fields are separated by blanks, and blanks at the start of a line are
skipped; the output fields are separated by one space. With -t, DELIM
separates fields both in the input and in the output, and every
DELIM starts a new field, empty ones too.

The files must be sorted on the join field in the order of its bytes.

## OPTIONS

- **-1** *FIELD*: join on field FIELD (from 1) of FILE1.
- **-2** *FIELD*: join on field FIELD of FILE2.
- **-a** *1* or *2*: print the lines of that file that had no pair
  too. Both may be given.
- **-v** *1* or *2*: print only the lines of that file that had no
  pair.
- **-e** *STRING*: with -o, print STRING for a field a line does not
  have.
- **-o** *LIST*: print the fields LIST names instead: `1.N` is field N
  of FILE1, `2.N` field N of FILE2, `0` the join field; separated by
  commas or blanks.
- **-t** *DELIM*: the field separator, which may be several
  characters and contain escapes such as `\t`.

## EXIT STATUS

0; 1 when a file cannot be opened or read; 2 when the output cannot
be written.

## EXAMPLES

    join users.txt quotas.txt
    join -t: -o 1.1,2.2 a.txt b.txt    # first field of a, second of b
    join -v 1 all.txt done.txt          # what is not done

## STANDARDS

POSIX join; a DELIM of more than one character is an extension.

## SEE ALSO

sort(1), comm(1), paste(1), cut(1)
