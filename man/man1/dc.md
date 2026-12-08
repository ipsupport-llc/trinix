# DC(1)

## NAME

dc - a desk calculator of any precision, in reverse Polish notation

## SYNOPSIS

    dc [-i] [FILE...]

## DESCRIPTION

**dc** reads commands from each FILE in turn and then from the
standard input, and works them on a stack. A number is pushed when it
is read; an operator pops its operands and pushes the result. Numbers
have as many digits as they need; the scale, the number of digits
kept after the point, is set with **k** (0 at the start).

A number is written with the digits `0`-`9` and `A`-`F` and at most
one point, in the input base (10 at the start). A negative number
starts with `_`, since `-` is the subtraction. `[text]` pushes a
string; brackets inside it must pair, and `\[` stands for a lone `[`.

There are registers, each named by one character after the command
that uses it, each holding a value, a stack of values and an array.
Spaces and newlines between commands are ignored; `#` starts a
comment that runs to the end of the line. An error prints a message
and goes on with the next command.

## COMMANDS

### Printing

- **p**: print the top of the stack and a newline, and leave it there.
- **n**: pop the top and print it without a newline.
- **P**: pop the top and print it without a newline: a string as it
  is, a number's integer part in base 100, as two-digit groups.
- **f**: print the whole stack, the top first.

### Arithmetic

- **+ - \* / %**: pop two numbers and push their sum, difference,
  product, quotient or remainder; the second popped is the left
  operand (`7 2 -` is 5). Division keeps scale digits after the point.
- **~**: pop two numbers and push the quotient, then the remainder.
- **^**: pop the exponent and the base and push the power.
- **v**: pop a number and push its square root.

### The stack

- **c**: empty the stack.
- **d**: push a copy of the top.
- **r**: swap the two top values.
- **z**: push the depth of the stack.
- **Z**: pop a value and push its number of digits, or a string's
  length.
- **X**: pop a value and push its number of fraction digits (0 for a
  string).

### Registers

- **s**R: pop the top into register R.
- **l**R: push a copy of register R's value (0 when it has none).
- **S**R: pop the top and push it on register R's stack.
- **L**R: pop register R's stack and push the value on the main stack.
- **:**R: pop an index, then a value, and store the value at that
  index of R's array.
- **;**R: pop an index and push the element of R's array at it.

### Bases and scale

- **i**: pop the input base, 2 to 16.
- **o**: pop the output base, 2 or more; a base above 16 prints each
  digit as a decimal group.
- **k**: pop the scale.
- **I**, **O**, **K**: push the input base, the output base or the
  scale.

### Strings and macros

- **x**: pop a string and run it as commands (a number is pushed back).
- **>**R, **<**R, **=**R: pop two numbers and run register R as a
  macro when the first popped (the top) is greater than, less than or
  equal to the second. **!>**R, **!<**R and **!=**R run it when the
  test fails.
- **?**: read a line from the standard input and push it as a string.
- **q**: leave the running macro and the one that called it; at the
  top level, exit.
- **Q**: pop N and leave N levels of macros.
- **!**: run the rest of the line as a shell command.

## OPTIONS

- **-i**: register names longer than one character: `sx` still names
  register x, `s"name"` names register `name` (up to 15 characters),
  and `s<N>` the register whose character code is N.

## EXIT STATUS

0; 1 when a FILE cannot be opened or memory runs out.

## EXAMPLES

    echo '2 k 1 3 / p' | dc         # .33
    echo '2 64 ^ p' | dc            # 18446744073709551616
    echo '16 o 255 p' | dc          # FF
    echo '[d p 1 + d 5 >a] sa 1 la x' | dc   # 1 to 4

## STANDARDS

dc is not in POSIX. This one is suckless's, with the usual commands of
the Unix dc and the arrays, ~, Z and X; -i is its own. There is no -e:
the commands come from files or the standard input. P prints a number
in base 100 rather than as the characters its value encodes.

## SEE ALSO

expr(1), sh(1)
