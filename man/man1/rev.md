# REV(1)

## NAME

rev - reverse the characters of each line

## SYNOPSIS

    rev [FILE...]

## DESCRIPTION

**rev** copies each FILE (or the standard input, when there is none
or a FILE is `-`) to the standard output with the characters of each
line in the reverse order. The newline stays at the end.

## EXIT STATUS

0 on success, 1 when a FILE could not be read or a write failed.

## EXAMPLES

    echo hello | rev
    rev names | sort | rev      # sort by the ends of the names

## STANDARDS

Not in POSIX; it is the BSD program. On riscv64 the characters are
UTF-8 sequences and are kept whole. On trivm a char is a code point;
but the test for where a character starts still looks at the bits of
a UTF-8 byte, so a code point whose low eight bits are 10xxxxxx
(U+0080 to U+00BF among them, such as `«` and `©`) is taken as part of
the character before it, and the two come out in their old order, as
if they were one character.

trinix corrects a fault of the upstream program, whose start test was
inverted and left plain ASCII lines unreversed.

## SEE ALSO

cat(1), sort(1), tail(1)
