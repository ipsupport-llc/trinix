# PRINTF(1)

## NAME

printf - write formatted text

## SYNOPSIS

    printf FORMAT [ARG...]

## DESCRIPTION

**printf** writes FORMAT to the standard output, replacing each
conversion in it (`%` and a letter, see FORMAT) by the next ARG
converted that way. When ARGs are left over after the end of FORMAT,
FORMAT is used again from its start, until all ARGs are used. A
conversion with no ARG left takes an empty string, which is 0 for the
numeric ones. No newline is added: write `\n` in FORMAT.

sh(1) has a printf builtin, which is what a command line typed at the
shell runs; this page describes the program /bin/printf, which other
programs (xargs(1), env(1)) run.

## FORMAT

Backslash escapes in FORMAT stand for characters: `\n` newline, `\t`
tab, `\\` backslash, `\a`, `\b`, `\e` (escape), `\f`, `\r`, `\v`,
`\"`, `\'`, `\NNN` the character of octal value NNN (one to three
digits), `\xHH` that of hexadecimal value HH (one or two digits).
`\c` ends the output there, and FORMAT is not used again.

A conversion is `%`, then optional flags (`-` left-align, `+` always
a sign, space, `0` pad with zeros, `#` alternate form), an optional
width, an optional `.` and precision, and a letter. The width or the
precision may be `*`, which takes it from the next ARG. `%%` writes a
`%`.

- `%s`: ARG as it is.
- `%b`: ARG with its backslash escapes replaced, as in FORMAT; a `\c`
  in it ends all output.
- `%c`: the first character of ARG.
- `%d`, `%i`: ARG as a signed integer, in decimal.
- `%o`, `%u`, `%x`, `%X`: ARG as an unsigned integer, in octal,
  decimal or hexadecimal.
- `%f`, `%F`, `%e`, `%E`, `%g`, `%G`, `%a`, `%A`: ARG as a
  floating-point number.

An integer ARG may be written in decimal, in octal with a leading
`0`, or in hexadecimal with a leading `0x`. An ARG that starts with
`'` or `"` stands for the code point of the character after it
(`printf %d "'A"` writes 65).

## EXIT STATUS

0 on success; 1 when an ARG was not a valid number (its conversion
writes what could be read, and a message goes to the standard error),
or the output could not be written. An unknown conversion letter stops
**printf** with status 1.

## EXAMPLES

    printf '%s\n' "$name"
    printf '%-10s %5d\n' apples 3 pears 12
    printf '%x\n' 255
    printf '%b' 'one\ttwo\n'

## STANDARDS

POSIX printf, with the floating conversions and `\e` and `\x` escapes
as additions. A width or precision may not be negative. On trivm a
character is one char, so `%c` and `'X` take one code point; on
riscv64 they take one UTF-8 character.

## SEE ALSO

sh(1), echo(1), seq(1)
