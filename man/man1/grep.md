# GREP(1)

## NAME

grep - print the lines that match a pattern

## SYNOPSIS

    grep [-EFHchilnqsvwx] [-e PATTERN] [-f FILE] [PATTERN] [FILE...]

## DESCRIPTION

**grep** reads each FILE (or the standard input, also for a FILE named
`-`) and prints the lines that match one of the patterns. The pattern
is the first argument unless -e or -f gives it. A pattern with
newlines in it is several patterns, one per line.

Patterns are POSIX basic regular expressions, extended ones with -E,
or plain strings with -F. With more than one FILE, each line printed
starts with the file's name and a colon.

## OPTIONS

- **-E**: the patterns are extended regular expressions.
- **-F**: the patterns are fixed strings.
- **-e** *PATTERN*: use PATTERN; may be given several times.
- **-f** *FILE*: read the patterns from FILE, one per line.
- **-c**: print only the number of matching lines of each file.
- **-l**: print only the names of the files that have a match.
- **-n**: put each line's number, and a colon, before it.
- **-q**: print nothing; exit with 0 at the first match.
- **-H**: always put the file name before a line.
- **-h**: never put the file name before a line.
- **-i**: ignore the difference between upper and lower case.
- **-s**: do not report files that cannot be read.
- **-v**: select the lines that do not match.
- **-w**: match only whole words: the match must start and end at
  word boundaries, where a word is letters, digits and `_` (every
  character from code point 128 up counts as a letter, so Cyrillic
  words are words too).
- **-x**: match only whole lines.

Of -c, -l, -n and -q only the last one given counts: `grep -c -n`
prints numbered lines, not a count.

## EXIT STATUS

0 when a line was selected, 1 when none was, 2 when a file could not
be read or the pattern is wrong.

## EXAMPLES

    grep root /etc/passwd
    grep -n TODO *.c
    grep -v '^#' /etc/rc.conf          # without the comments
    grep -E 'warn|err' log.txt
    grep -l -i tryte *.md
    ps | grep -q httpd && echo running

## STANDARDS

POSIX grep; -H, -h and -w are extensions. There is no recursion (-r;
find(1) and xargs(1) do it), no -o and no lines of context (-A, -B,
-C). With -F, -w is ignored: the string matches anywhere.

-w puts the pattern between the word boundaries `\<` and `\>`, which
the C library's regular expressions take in both basic and extended
patterns, as GNU's do; they may be written in a pattern too.

## SEE ALSO

sed(1), find(1), xargs(1), ed(1)
