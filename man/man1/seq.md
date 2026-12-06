# SEQ(1)

## NAME

seq - print a sequence of numbers

## SYNOPSIS

    seq [-w] [-f FORMAT] [-s SEP] [FIRST [STEP]] LAST

## DESCRIPTION

**seq** prints the numbers from FIRST (default 1) to LAST, adding STEP
(default 1) each time, one a line. STEP may be negative, to count
down, and the numbers may have fractions or exponents (`0.5`, `1e3`).
A negative FIRST would be read as an option: put `--` before it
(`seq -- -3 3`).

The numbers are written with as many digits after the point as the
most any of FIRST, STEP and LAST was written with: `seq 1 0.5 2`
prints 1.0, 1.5, 2.0.

Nothing is printed when STEP is 0 or LAST cannot be reached from
FIRST in STEP's direction.

## OPTIONS

- **-f** *FORMAT*: write each number by the printf(1) FORMAT, which
  must hold exactly one floating conversion (`%f`, `%e`, `%g` or
  `%a`, in either case, with flags, width and precision) and may hold
  `%%`.
- **-s** *SEP*: put SEP between the numbers instead of a newline; a
  newline still ends the output. SEP is taken as it is (no escapes).
- **-w**: pad the numbers with leading zeros to the same width.

## EXIT STATUS

0 when the numbers were printed; 1 when there was none to print (STEP
0 or LAST out of reach), a number was not valid, or the output could
not be written.

## EXAMPLES

    seq 5
    seq 10 -2 0
    seq -w 8 10           # 08 09 10
    seq -s, 1 5           # 1,2,3,4,5
    seq -f 'file%03g.txt' 3

## STANDARDS

Not in POSIX; it is the program of the Plan 9 and GNU systems, without
GNU's long options. -s does not read backslash escapes.

## SEE ALSO

printf(1), xargs(1)
