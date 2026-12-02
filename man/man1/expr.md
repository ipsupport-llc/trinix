# EXPR(1)

## NAME

expr - evaluate an expression

## SYNOPSIS

    expr EXPRESSION

## DESCRIPTION

**expr** evaluates the expression its arguments make and prints the
result. Each operand and each operator is a separate argument, so
they are separated by spaces, and the characters the shell takes for
its own, `*`, `(`, `)`, `<`, `>`, `|` and `&`, must be quoted.

Operands are integers (with an optional `-`) or strings. The
operators, from the loosest binding to the tightest:

- *A* `|` *B*: A if it is not null, else B.
- *A* `&` *B*: A if neither A nor B is null, else 0.
- *A* `=` *B*, `!=`, `<`, `<=`, `>`, `>=`: 1 if the comparison holds,
  else 0. Two integers are compared as numbers, anything else as
  strings.
- *A* `+` *B*, *A* `-` *B*: the sum and the difference.
- *A* `*` *B*, *A* `/` *B*, *A* `%` *B*: the product, the quotient and
  the remainder of integers.
- *A* `:` *RE*: match A against the basic regular expression RE,
  anchored at the start of A. Without `\(` `\)` in RE the result is
  the number of characters matched (0 if none); with them, the part
  that `\(` `\)` matched (empty if none).
- `(` *EXPRESSION* `)`: grouping.

Operators of the same level are worked from left to right.

A value counts as null when it is an empty string or a 0 that an
operator computed; an argument written `0` is a string and does not
(see STANDARDS).

## EXIT STATUS

0 when the result is not null, 1 when it is, 2 for an
invalid expression (a missing operand, a string where an integer is
needed, a division by 0), 3 for another error.

## EXAMPLES

    i=$(expr $i + 1)
    expr 7 \* \( 2 + 3 \)                  # 35
    expr "$file" : '.*\.\(.*\)'            # the extension
    expr "$name" : '.*'                    # the length of $name
    if expr "$x" '>' 10 >/dev/null; then echo big; fi

## STANDARDS

POSIX expr. There are none of the words some systems add (length,
substr, index, match). POSIX takes an argument `0` for null as well,
so there `expr 0` exits with 1 and `expr 0 '|' 5` prints 5; here
they exit with 0 and print 0.

## SEE ALSO

test(1), sh(1), dc(1), grep(1)
