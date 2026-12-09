# UNIQ(1)

## NAME

uniq - drop or count repeated lines

## SYNOPSIS

    uniq [-c] [-d | -u] [-f FIELDS] [-s CHARS] [INPUT [OUTPUT]]

## DESCRIPTION

**uniq** reads INPUT (or the standard input, when INPUT is missing or
`-`) and writes it to OUTPUT (or the standard output), writing only
the first line of each run of equal adjacent lines. Equal lines that
are not next to each other stay: sort(1) the input first to bring them
together.

## OPTIONS

- **-c**: put before each line the number of times it came, in seven
  columns and a space.
- **-d**: write only the lines that were repeated (once each).
- **-u**: write only the lines that were not repeated. With both -d and
  -u nothing is written.
- **-f** *FIELDS*: ignore the first FIELDS fields of each line when
  comparing; a field is a run of blanks (space or tab) and the
  non-blanks after it.
- **-s** *CHARS*: ignore the first CHARS characters when comparing,
  after the fields skipped by -f.

## EXIT STATUS

0 on success, 1 when INPUT could not be read or OUTPUT written.

## EXAMPLES

    sort words | uniq
    sort words | uniq -c | sort -n -r    # the most frequent first
    uniq -d list                          # what appears twice in a row

## STANDARDS

POSIX uniq, with -c, -d, -f, -s and -u. On trivm -s counts chars (code
points); on riscv64 it counts bytes, so a UTF-8 character may count as
several.

## SEE ALSO

sort(1), comm(1), cut(1)
