# DIFF(1)

## NAME

diff - compare files line by line

## SYNOPSIS

    diff [-bdiNqrw] [-c | -e | -f | -u | -C N | -U N] FILE1 FILE2

## DESCRIPTION

**diff** compares FILE1 with FILE2 and prints what has to change in
FILE1 to make it FILE2: the lines that differ, as few of them as it
finds. `-` names standard input. When one operand is a directory and
the other a file, the file of the same name in the directory is
compared.

The default output is the classic one: commands such as `5c5`, `8,9d7`
or `3a4,6`, the lines of FILE1 after `< ` and those of FILE2 after
`> `, with `---` between the two when lines change. -u and -c add
lines of context and are what patch(1) and most tools read; -e is a
script for ed(1). A file whose last line has no newline shows the line
followed by `\ No newline at end of file`, which patch(1) understands
(an ed script cannot say it: ed ends the line).

A file with a NUL character in its first 8192 is binary: diff then
only says `Binary files FILE1 and FILE2 differ`, or nothing when the
two are the same.

With two directories, diff compares the files of the same name in
each, in the order of their names. Before the differences of each such
pair it prints `diff OPTIONS FILE1 FILE2`. A name in one directory only
is `Only in DIR: NAME`; directories in both are `Common subdirectories:
DIR1/NAME and DIR2/NAME` unless -r goes into them; a directory in one
and a file in the other are reported as such. A directory that
contains itself through symbolic links is reported and not gone into
again.

Text is lines of characters: on trivm a character is a code point (a
tryte), on riscv64 a byte of UTF-8. -i compares letters of every
script that has case (Latin, Greek, Cyrillic, Armenian, Georgian and
the rest of Unicode's simple case mappings, through towlower(3)); on
riscv64 it reads the UTF-8 for that.

diff finds the changes with Myers' O(ND) algorithm, in linear space. A
line that does not occur in the other file at all is a change at once,
so files that have little in common are fast. When the search for a
part of the files goes more than 1024 edits deep without a result, it
settles for the best point it has reached: the diff is still correct
but may be longer than the shortest one; -d makes it search to the
end.

This is trinix's own diff, a package (`/pkg/bin/diff`), on every new
disk.

## OPTIONS

The options come before the files: `diff -u a b`, not `diff a b -u`.
Of the output formats the last one given counts.

- **-c**: context format, with 3 lines of context: a header `*** FILE1
  TIME` and `--- FILE2 TIME`, then each hunk's lines of FILE1 and of
  FILE2, a changed line marked `! `, a deleted one `- `, an added one
  `+ `. A hunk that only adds lines leaves FILE1's lines out (its
  `*** L,N ****` line stays), one that only deletes leaves out
  FILE2's, as GNU and BSD diff do and patch(1) expects.
- **-C** *N*: the same with N lines of context.
- **-u**: unified format, with 3 lines of context: `--- FILE1 TIME`,
  `+++ FILE2 TIME`, then hunks `@@ -L,N +L,N @@` with the lines marked
  ` `, `-` and `+`.
- **-U** *N*: the same with N lines of context.
- **-e**: an ed(1) script that turns FILE1 into FILE2, the last change
  first. A line that is a single `.` is written as `..` and an `s/.//`
  command after it takes the dot back off.
- **-f**: like -e, the first change first, the letter before the
  numbers (`c5 7`); not for ed.
- **-q**: only say `Files FILE1 and FILE2 differ`.
- **-b**: blanks (spaces, tabs, carriage returns, form feeds) at the
  end of a line do not count, and a run of them counts as one.
- **-w**: blanks do not count at all.
- **-i**: upper and lower case letters are the same.
- **-r**: with directories, go into the subdirectories.
- **-N**: a file that exists in one directory only is compared with an
  empty file, so its whole text shows (with -r, a directory with an
  empty one); also for a missing FILE1 or FILE2, and for the file of
  the same name that a DIRECTORY operand lacks (`diff -N dir file`). Its time in a -c or
  -u header is the epoch, which patch(1) takes as a file to create or
  remove.
- **-d**: no bound on the search: the shortest diff however long it
  takes.

## EXIT STATUS

0 when the files are the same, 1 when they differ, 2 when there was
trouble (a file missing or unreadable, a wrong command line). With
directories, 2 if any pair had trouble, else 1 if any differed.

## EXAMPLES

    diff -u notes.old notes > notes.patch
    diff -ruN src.orig src > changes.patch
    diff -q a b && echo same
    (diff -e old new; echo w) | ed -s old

## STANDARDS

POSIX diff: the default, -c, -C, -e, -f, -u and -U formats as POSIX
writes them (the -c header time as `%a %b %e %T %Y`, the -u one as
`%Y-%m-%d %H:%M:%S.NNNNNNNNN %z`, a tab after the name in both), -b and
-r, the "Only in", "Common subdirectories" and `diff OPTIONS FILE1
FILE2` lines, and the exit status. -d, -i, -N, -q and -w are common
additions, with the meaning other systems give them. Not here: long
options, -a, -D, -I, -L, -n, -p, -s, -t, -T, -x, -X, -y.

## SEE ALSO

patch(1), cmp(1), comm(1), ed(1), towlower(3), pkg(8)
