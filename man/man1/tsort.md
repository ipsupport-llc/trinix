# TSORT(1)

## NAME

tsort - sort items so that each comes before those that depend on it

## SYNOPSIS

    tsort [FILE]

## DESCRIPTION

**tsort** reads pairs of items from FILE (or the standard input, when
FILE is missing or `-`) and prints all the items, one a line, in an
order where the first item of every pair comes before the second: a
topological sort. Items are words separated by blanks or newlines,
taken two by two; a pair of the same item twice (`a a`) adds the item
without an order.

When the pairs make a loop (`a b`, `b a`), no order can satisfy them
all: **tsort** says `loop detected between X and Y` on the standard
error for each loop it meets, and still prints every item.

## EXIT STATUS

0 when the items were sorted, 1 when there was a loop, 2 on an error
(FILE could not be read, an odd number of items).

## EXAMPLES

    printf '%s\n' 'libc prog' 'libm prog' 'libc libm' | tsort

prints libc, libm, prog.

## STANDARDS

POSIX tsort. Where the pairs leave the order of items free, the order
**tsort** picks is not defined.

## SEE ALSO

sort(1), make(1)
