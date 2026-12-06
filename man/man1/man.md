# MAN(1)

## NAME

man - show a page of the manual

## SYNOPSIS

    man [-s SECTION | SECTION] NAME...
    man -k WORD...
    man -f NAME...
    man -w [-s SECTION | SECTION] NAME...
    man ./FILE.md

## DESCRIPTION

**man** finds the page of each NAME and shows it with **mdv**(1): on a
terminal it is laid out for the window and paged (Space and b page,
/ searches, :n and :p move between several pages, q quits); when the
output is not a terminal the laid-out text is printed, MANWIDTH
columns wide.

A page is the file `manS/NAME.md` in one of the manual's directories,
for S in the order 1, 8, 2, 3, 4, 5, 6, 7, 9: commands first, then
administration, system calls, the library, devices, file formats and
overviews. A page may describe several names: when NAME has no file
of its own, **man** looks for it in the NAME lines of the pages (so
`man geteuid` shows getuid(2), and `man less` shows more(1)).

An argument with a slash in it is a file, shown as it is: a page being
written can be read before it is installed.

The pages are Markdown in a fixed shape, described in man(7).

## OPTIONS

- **-s** *SECTION*, or *SECTION* as the first argument: look only in
  that section (`man 2 read`, `man -s 2 read`).
- **-k** *WORD*: every page whose NAME line holds WORD, without regard
  to case, as `name(S) - what it is` (what other systems call
  apropos).
- **-f** *NAME*: the NAME lines of the pages that describe NAME (whatis).
- **-w**: print where the pages are instead of showing them.

## EXIT STATUS

0 when every NAME had a page (with -k and -f: every WORD or NAME found
something), 1 when one did not, 2 for a wrong command line.

## ENVIRONMENT

- **MANPATH**: the manual's directories, separated by colons. Without
  it: `/usr/share/man:/pkg/share/man:/usr/local/share/man`.
- **MANWIDTH**: the width of the printed text when the output is not a
  terminal (80 by default).
- **PATH**: where **mdv** is found (else /bin/mdv).

## FILES

- `/usr/share/man/manS/NAME.md`: the base system's pages.
- `/pkg/share/man/manS/NAME.md`: the pages of the installed packages,
  links into their store directories (pkg(8)).
- `/usr/local/share/man`: pages of your own.

## EXAMPLES

    man sh              # the shell, its builtins among it
    man 2 fork          # the system call, not a command of that name
    man -k directory    # what has to do with directories
    man ls | grep -- -l # the page as text, through a pipe

## STANDARDS

POSIX's man has -k and a list of names; this one adds -f, -w, -s and
section numbers, as the BSDs do. The pages are Markdown, not troff:
there is no nroff, no catman pages and no whatis database (-k and -f
read the NAME lines of every page, which is fast enough at the size of
the manual).

## SEE ALSO

mdv(1), more(1), man(7), intro(7)
