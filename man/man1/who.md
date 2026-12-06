# WHO(1)

## NAME

who - who is logged in

## SYNOPSIS

    who [-mTu] [-abdHlpqrst] [FILE]
    who am i

## DESCRIPTION

**who** reads the login records (utmpx(5)) and prints a line for each
user logged in: the name, the terminal, the time of the login and,
for an ssh session, the address it came from in parentheses:

    user     console      Dec  1 09:12
    user     pts/0        Dec  1 10:40 (10.0.2.2)

The console's session is recorded by login(8), an ssh session with a
terminal by dropbear(8). `who am i` (or **-m**) shows only the line of
the terminal on standard input.

FILE reads the records from another file than /var/run/utmpx.

## OPTIONS

- **-a**: all of -b, -d, -l, -p, -r, -t, -T and -u.
- **-b**: the time of the boot, as `system boot`.
- **-d**: the sessions that have ended (their records are kept until
  the line is used again or the system boots).
- **-H**: a line of column headings first.
- **-l**: lines waiting for a login, as `LOGIN`.
- **-m**: only the terminal on standard input; nothing when it is not a
  terminal.
- **-p**: processes init started.
- **-q**: only the names, on one line, then `# users=N`.
- **-r**: the run level.
- **-s**: the users (the default).
- **-t**: changes of the clock.
- **-T**: after the name, `+` if others may write to the terminal
  (its mode lets the group or others write), `-` if not, `?` if it
  cannot be looked at.
- **-u**: after the time, how long the terminal has been idle (`.`
  under a minute, `HH:MM`, `old` after a day) and the pid of the
  session's process.

trinix writes no records for -l, -p, -r and -t, so they print nothing.

## EXIT STATUS

0; 1 when FILE cannot be opened or, for `who am i`, standard input is
not a terminal; 2 for a wrong command line.

## FILES

- /var/run/utmpx: the login records (utmpx(5)).

## EXAMPLES

    who
    who -q
    who am i
    who -b
    who -HTu

## STANDARDS

POSIX who. The idle time of -u is the time since the terminal's
device file was last modified, since TFS keeps no access times; reading
and typing on the terminal do not change it, so the column says
little. Nothing is written for -l, -p, -r and -t; there is no wtmp, so
nothing before the last boot is shown. A record file is data anyone
can write: who prints a control character in its names as `?`, and
stats a line's /dev file (for -T and -u) only when the line is a
plain name under /dev and the file a character device; else it shows
`?`.

## SEE ALSO

utmpx(5), login(8), dropbear(8), id(1), whoami(1), tty(1)
