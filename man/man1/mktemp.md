# MKTEMP(1)

## NAME

mktemp - make a file or directory with a new name

## SYNOPSIS

    mktemp [-dqu] [-p DIR | -t] [TEMPLATE]

## DESCRIPTION

**mktemp** makes a new, empty file (or with **-d** a directory) whose
name no other file has, and prints its path. The name is TEMPLATE with
its trailing `X` characters replaced by letters; without TEMPLATE it
is `tmp.XXXXXXXXXX`.

Where it goes:

- with no TEMPLATE, or with **-p** or **-t**: in the directory named
  by TMPDIR if that is set, else in DIR of **-p**, else in /tmp;
- with a TEMPLATE and neither option: TEMPLATE is a path, taken from
  the current directory when it is relative.

The file is made readable and writable by its owner alone (0600), a
directory 0700.

## OPTIONS

- **-d**: make a directory, not a file.
- **-p** *DIR*: put the name in DIR, unless TMPDIR is set.
- **-t**: put the name in TMPDIR or /tmp; TEMPLATE must then be a
  single name with no `/` in it (unless -p is also given).
- **-q**: print no message when the file cannot be made; just exit 1.
- **-u**: remove the file or directory again before printing its name
  (unsafe: another program may take the name in the meantime).

## EXIT STATUS

0 when the file or directory was made, 1 when not.

## ENVIRONMENT

- **TMPDIR**: the directory for names made with no TEMPLATE, -p or -t;
  it takes precedence over -p.

## FILES

- `/tmp`: where the names go by default.

## EXAMPLES

    f=$(mktemp)
    d=$(mktemp -d)
    mktemp -t build.XXXXXX
    mktemp ./draft.XXXX

## STANDARDS

It follows the BSD mktemp, including TMPDIR being preferred to -p,
without long options. The letters trinix's library puts in place of the X
characters are lower case a to z, derived from the process ID and the
time. For a file up to 100 names are tried before mktemp gives up; for
a directory one name is tried.

## SEE ALSO

sponge(1), sh(1), hier(7)
