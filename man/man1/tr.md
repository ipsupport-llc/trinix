# TR(1)

## NAME

tr - translate or delete characters

## SYNOPSIS

    tr [-c] SET1 SET2
    tr [-c] -s SET1 [SET2]
    tr [-c] -d SET1

## DESCRIPTION

**tr** copies its standard input to its standard output, changing
characters on the way. **tr** reads no files: send them in with `<`.

- With SET1 and SET2, each character found in SET1 is replaced by the
  character at the same place in SET2. When SET2 is shorter, its last
  character stands for the rest of SET1.
- With **-d**, the characters in SET1 are deleted.
- With **-s** and SET1 alone, each run of one character from SET1 is
  squeezed to one. With **-s** and both sets, the characters are
  translated first and then runs of a character of SET2 are squeezed.

A set is written as its characters, with these forms besides:

- `A-Z`: the characters from A to Z, by code point.
- `[:CLASS:]`: the characters of a class: `alnum`, `alpha`, `blank`,
  `cntrl`, `digit`, `graph`, `lower`, `print`, `punct`, `space`,
  `upper`, `xdigit`. In SET2 only `[:lower:]` and `[:upper:]` may
  stand, to change the case of what SET1 matched (`tr
  '[:upper:]' '[:lower:]'`).
- `[=C=]`: the character C.
- `[C*N]`: in SET2, C repeated N times (N in octal when it starts with
  `0`); `[C*]` repeats C to the length of SET1.
- Backslash escapes: `\n`, `\t`, `\\`, `\a`, `\b`, `\e`, `\f`, `\r`,
  `\v`, `\NNN` (octal), `\xHH` (hexadecimal).

## OPTIONS

- **-c**, **-C**: use the complement of SET1, every character that is
  not in it; when translating, all of them become the last character
  of SET2.
- **-d**: delete the characters of SET1.
- **-s**: squeeze runs of a repeated character to one.

## EXIT STATUS

0 on success, 1 on a wrong set or a failed write.

## EXAMPLES

    tr a-z A-Z < in > out
    tr -d '\r' < dos.txt > unix.txt
    tr -s ' ' < table
    tr -cs '[:alnum:]' '\n' < text    # one word a line

## STANDARDS

POSIX tr, except that -d and -s cannot be given together (`tr -ds`
is refused), equivalence classes `[=C=]` mean only C itself, and the
order of a range and of the classes is by code point, not by any
language. With -s and SET1 alone, -c is ignored. On trivm a character
is one char (a code point); on riscv64 the input and the sets are
UTF-8, and a range or class can hold any Unicode character.

## SEE ALSO

sed(1), cut(1), expand(1)
