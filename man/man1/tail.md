# TAIL(1)

## NAME

tail - print the end of files

## SYNOPSIS

    tail [-f] [-n [+]NUM | -c [+]NUM | -m [+]NUM | -NUM] [FILE...]

## DESCRIPTION

**tail** prints the last 10 lines of each FILE (or of the standard
input, when there is none or a FILE is `-`). With more than one FILE,
each is headed by a line `==> FILE <==`, with an empty line before
every head but the first.

A NUM with a `+` before it counts from the start instead: `-n +5`
prints from the fifth line to the end.

## OPTIONS

- **-n** *NUM*: the last NUM lines; **-n** *+NUM*: from line NUM on.
- **-NUM**: the same as -n NUM.
- **-c** *NUM*: the last NUM characters; **-c** *+NUM*: from character
  NUM on. On trivm a character here is a char (a tryte), on riscv64 a
  byte.
- **-m** *+NUM*: from character NUM on, counting UTF-8 characters on
  riscv64 and chars on trivm. For **-m** *NUM* without `+`, see BUGS.
- **-f**: after printing the end of FILE, keep watching it and print
  what is added, checking once a second, until killed. When the file
  gets shorter, **tail** says `file truncated` on the standard error
  and prints it again from the start. -f takes a single FILE, which
  must be a regular file or a FIFO (`-` for the standard input when
  that is a pipe); for anything else, and with no FILE at all, -f is
  ignored.

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed. With
-f, **tail** runs until it is killed.

## EXAMPLES

    tail /var/log/messages
    tail -n 50 -f /var/log/messages
    tail -n +2 table.csv          # all but the first line
    tail -c 100 data

## BUGS

`-m NUM` (the last NUM characters) tests for the start of a character
the wrong way round: for text of plain ASCII, and for nearly any text on
trivm, it prints the whole input, and for other UTF-8 text on riscv64
it cuts in the wrong place. Use `-m +NUM`, or -c on trivm, where a
char is a character.

## STANDARDS

POSIX tail, with -c, -f and -n; -m and the old form -NUM are
additions. POSIX's -f also follows the standard input when no FILE is
given; this one needs it named as `-`.

## SEE ALSO

head(1), cat(1), more(1), sed(1)
