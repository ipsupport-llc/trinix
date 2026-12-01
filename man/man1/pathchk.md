# PATHCHK(1)

## NAME

pathchk - check that path names are valid and portable

## SYNOPSIS

    pathchk [-pP] PATH...

## DESCRIPTION

**pathchk** checks each PATH and says what is wrong with the first one
that fails, then exits. By default it checks against this system:

- that every directory on the way that exists can be searched (a PATH
  that does not exist is fine, as is a symbolic link that points
  nowhere);
- that PATH is shorter than `PATH_MAX` (256 on trinix);
- that no component is longer than `NAME_MAX` (23 on trinix).

It does not make or open anything.

## OPTIONS

- **-p**: check the lengths for portability to any POSIX system
  instead of this one: PATH is shorter than 256 and no component is
  longer than 14; also, only the letters A-Z and a-z, the digits, `.`,
  `_`, `-` and `/` may appear.
- **-P**: also fail an empty PATH, or one with a component that starts
  with `-`.

## EXIT STATUS

0 when every PATH passed, 1 when one failed.

## EXAMPLES

    pathchk /home/me/notes.txt
    pathchk -p -P "$name"

## STANDARDS

POSIX pathchk, with -p and -P. It stops at the first PATH that fails,
where POSIX goes on to check the others. `NAME_MAX` on trinix's file
system is 23, far less than on most systems, so a name that is
portable by -p (14 or fewer) is always valid here, but a longer one may
not be.

## SEE ALSO

ls(1), hier(7)
