# TOUCH(1)

## NAME

touch - change file times, or make empty files

## SYNOPSIS

    touch [-acm] [-d TIME | -t TIME | -T SECONDS | -r REFERENCE] FILE...

## DESCRIPTION

**touch** sets the modification time of each FILE to now (or to the
time given), making FILE as an empty file when it does not exist.

trinix's file system keeps one time per file, the modification time;
the access and status-change times that stat(2) reports are copies of
it. So touch can set only that one: the access-time choices below
change nothing.

## OPTIONS

- **-c**: do not make a FILE that does not exist.
- **-m**: change the modification time (the default, with -a).
- **-a**: change the access time. Given without -m, it does nothing at
  all on trinix: no time changes, and a missing FILE is not made.
- **-t** *TIME*: use TIME, written `[[CC]YY]MMDDhhmm[.ss]`:
  the year (four digits, or two for 1969-2068; this year when left
  out), month, day, hour, minute and optional seconds.
- **-d** *TIME*: use TIME written `YYYY-MM-DDThh:mm:ss`, with an
  optional `Z` at the end. -d and -t take each other's forms too.
- **-T** *SECONDS*: use the time SECONDS seconds after the start of
  1970 (UTC).
- **-r** *REFERENCE*: use the time of the file REFERENCE.

## EXIT STATUS

0 when every FILE was done; 1 on an error, which stops **touch** at
that FILE.

## EXAMPLES

    touch newfile
    touch -t 202612010930 report
    touch -d 2026-12-01T09:30:00 report
    touch -r old.c new.c
    touch -c maybe          # only if it exists

## STANDARDS

POSIX touch, with -a, -c, -d, -m, -r and -t; -T is an addition. -d
takes only the form above: no fractions of a second and no space in
place of the `T`. On trinix only the modification time exists (see
DESCRIPTION), and the local time is always UTC: TIME is read as UTC
with or without the `Z`.

## SEE ALSO

ls(1), date(1), stat(2), utime(2)
