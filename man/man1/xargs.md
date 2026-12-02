# XARGS(1)

## NAME

xargs - build command lines from the standard input and run them

## SYNOPSIS

    xargs [-0prtx] [-E EOFSTR] [-I REPLSTR] [-n NUM] [-P MAXPROCS] [-s SIZE]
          [COMMAND [ARG...]]

## DESCRIPTION

**xargs** reads words from its standard input and runs COMMAND (by
default `/bin/echo`) with its ARGs followed by as many of the words as
fit, as many times as it takes to use them all up.

Words are separated by blanks and newlines. Single or double quotes
keep blanks in a word (a quoted part ends at the next quote of the
same kind; newlines inside it are dropped); a backslash makes the
character after it plain.

A command line holds at most SIZE characters, by default the
system's limit less 4096 for the environment, which on trinix leaves
15587. When there is no input, COMMAND is not run at all.

## OPTIONS

- **-n** *NUM*: put at most NUM words on each command line.
- **-s** *SIZE*: make each command line at most SIZE characters long.
- **-x**: stop when a word does not fit on a command line, instead of
  running the command with fewer words.
- **-I** *REPLSTR*: run COMMAND once for each input line, replacing
  REPLSTR in each ARG by the line (blanks in it are kept, but not at
  its start); implies -x. An ARG grows to 255 characters at most:
  replacing stops before it would grow further.
- **-0**: the words are separated by NUL characters, and quotes and
  backslashes are plain characters (to read the output of
  `find -print0`).
- **-E** *EOFSTR*: take a word equal to EOFSTR as the end of the input.
- **-P** *MAXPROCS*: run up to MAXPROCS commands at once.
- **-t**: write each command line to the standard error before running
  it.
- **-p**: write each command line to the standard error, ask `?...`
  on /dev/tty and run it only on an answer that starts with `y`.
- **-r**: accepted; the command is never run on empty input anyway.

## EXIT STATUS

- 0: every command exited with 0.
- 123: a command exited with a status from 1 to 125, or a write
  failed.
- 124: a command exited with 255; **xargs** stops at once.
- 125: a command was killed by a signal; **xargs** stops at once.
- 126: COMMAND was found but could not be run.
- 127: COMMAND was not found.
- 1: an error in **xargs** itself (a quote left open, a word too long
  for any command line).

## FILES

- `/dev/tty`: where -p reads its answers.

## EXAMPLES

    find . -name '*.o' | xargs rm
    find . -name '*.c' -print0 | xargs -0 grep -l main
    ls *.txt | xargs -I {} cp {} {}.bak
    seq 1 10 | xargs -n 2
    printf '%s\n' a b c | xargs -P 3 -n 1 gzip

## STANDARDS

POSIX xargs, with -0, -E, -I, -n, -p, -r, -s, -t and -x, and -P as on
the BSD and GNU systems. Missing: -L (a number of input lines a command). Each
command line also holds at most 10000 words. Unlike GNU xargs, it
does not run the command once when there is no input.

## SEE ALSO

find(1), sh(1), echo(1)
