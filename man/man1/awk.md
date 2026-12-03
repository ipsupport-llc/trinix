# AWK(1)

## NAME

awk - pattern scanning and processing language

## SYNOPSIS

    awk [-F FS | --csv] [-v VAR=VALUE]... 'PROGRAM' [FILE | VAR=VALUE]...
    awk [-F FS | --csv] [-v VAR=VALUE]... -f PROGFILE... [FILE | VAR=VALUE]...

## DESCRIPTION

**awk** reads its input, the FILEs in turn (standard input when there
is none, or for `-`), record by record, splits each record into fields
and runs the PROGRAM on it. An operand `VAR=VALUE` among the FILEs
sets VAR when awk gets to it. This is The One True Awk, the second
edition, a package on trinix (`/pkg/bin/awk`).

### The program

A program is a list of `PATTERN { ACTION }` items. For each record,
every item whose PATTERN matches runs its ACTION. A missing PATTERN
matches every record; a missing ACTION prints the record. Patterns:

- `BEGIN`, `END`: before the first record is read and after the last;
- an expression: matches when it is true (a nonzero number or a
  non-empty string);
- `/REGEX/`: the record matches the extended regular expression;
- `PAT1, PAT2`: the records from one matching PAT1 to the next one
  matching PAT2.

Actions are statements, separated by newlines or `;`, grouped with
`{ }`:

    if (E) S [else S]     while (E) S     do S while (E)
    for (E; E; E) S       for (VAR in ARRAY) S
    break  continue  next  nextfile  exit [E]  return [E]
    delete ARRAY[E]       delete ARRAY
    print [E, ...] [> FILE | >> FILE | | COMMAND]
    printf FORMAT, E, ... [> FILE | >> FILE | | COMMAND]
    getline [VAR] [< FILE]     COMMAND | getline [VAR]

`function NAME(PARAMS) { ... }` defines a function; extra parameters
serve as local variables, and arrays are passed by reference.

### Values

Values are strings or floating-point numbers, converted as they are
used: a string that looks like a number compares as one. Variables
need no declaration and start empty (0 as a number). Arrays are
associative: `a[k]`, `(k in a)`, `a[i, j]` with SUBSEP between the
keys. Fields are `$0` (the record), `$1` to `$NF`; assigning to a
field rebuilds `$0` with OFS.

The operators, from the lowest: `?:`, `||`, `&&`, `in`, `~` and `!~`
(regular expression match), `< <= != == > >=`, concatenation
(adjacent expressions), `+ -`, `* / %`, unary `! + -`, `^` (also
`**`), `++ --`, and `$`. Assignments: `= += -= *= /= %= ^=`.

### Built-in variables

| variable | what |
|---|---|
| NR, FNR | the record's number, in all the input and in this file |
| NF | the number of fields of the record |
| FILENAME | the file being read |
| FS | the field separator: a space (the default) splits at runs of blanks, one other character at it, a longer string is a regular expression |
| RS | the record separator: a newline; one character; an empty string, paragraphs; longer, a regular expression |
| OFS, ORS | what print puts between fields (a space) and after a record (a newline) |
| OFMT, CONVFMT | the format of numbers in print and in conversions to strings (`%.6g`) |
| SUBSEP | between the keys of `a[i, j]` |
| RSTART, RLENGTH | set by match |
| ARGC, ARGV | the command line's operands |
| ENVIRON | the environment, by name |

### Built-in functions

- **Strings**: `length(S)` (also of an array), `substr(S, M[, N])`,
  `index(S, T)`, `split(S, A[, FS])`, `sub(RE, REPL[, TARGET])` and
  `gsub` (in REPL `&` is the matched text), `match(S, RE)`,
  `sprintf(FMT, ...)`, `tolower(S)`, `toupper(S)`.
- **Numbers**: `int`, `sqrt`, `exp`, `log`, `sin`, `cos`, `atan2(Y, X)`,
  `rand()` (from 0 up to 1), `srand([SEED])`.
- **Input and output**: `close(FILE or COMMAND)`, `fflush([FILE])`,
  `system(COMMAND)`, which runs it with sh(1) and returns its status.

printf and sprintf take the formats of printf(3) for one value each:
`%c %d %i %o %x %X %u %e %E %f %F %g %G %s %%`, with flags, widths
and precisions.

### Characters

Text is taken as UTF-8, so `length`, `substr`, `index`, `match`,
`printf %c` and the regular expressions count and take characters, not
bytes. On trivm a char is a whole code point, which is one character
there; a code point beyond U+2671, which a tryte cannot hold, prints
as `?`. toupper and tolower change ASCII, Latin-1, Greek and Cyrillic
letters.

## OPTIONS

- **-F** *FS*: the field separator (`-F t` is a tab).
- **--csv**: the input is comma-separated values: fields split at
  commas outside double quotes, `""` inside quotes a quote.
- **-v** *VAR*=*VALUE*: set VAR before the program starts (before
  BEGIN).
- **-f** *PROGFILE*: read the program from PROGFILE; several -f are
  joined.
- **-safe**: a program that calls system, uses a pipe or prints to a
  file is an error, and ENVIRON is empty.
- **--version**: print awk's version.
- **--**: the end of the options.

## EXIT STATUS

0; the value of `exit E` when the program gives one; 2 for an error in
the program or while it runs (a division by zero, a file that cannot
be opened for output); 1 when awk is run with no arguments at all.

## ENVIRONMENT

- All of it is in ENVIRON (not with -safe).
- **POSIXLY_CORRECT**: when set, `\\x` in the REPL of sub and gsub
  gives `\x`, as POSIX says.

## EXAMPLES

    awk '{ print $2 }' FILE
    awk -F: '$3 >= 1000 { print $1 }' /etc/passwd
    awk '{ n[$1]++ } END { for (w in n) print n[w], w }' words
    ls -l | awk '{ s += $5 } END { print s }'
    awk 'length($0) > 72 { print FILENAME ": " FNR }' *.c

## STANDARDS

POSIX awk, as The One True Awk has it; among its additions are
`--csv`, `-safe`, `--version`, `**` and a regular expression as RS.
The second edition counts characters in UTF-8; POSIX leaves the
character set to the locale, and trinix has only the C locale.

On trinix the libc has no floating-point exception flags, so awk sees a
domain or range error of the math functions only through `errno`. On
trivm the numbers are ternary doubles, as in lua(1): there is no -0.0,
and an overflow does not give infinity. awk is a package, in the set
a new disk has; `pkg remove awk` takes it away. It is under Lucent's
MIT-style license (ports/awk/LICENSE).

## SEE ALSO

sed(1), grep(1), sh(1), printf(1), lua(1), pkg(8)
