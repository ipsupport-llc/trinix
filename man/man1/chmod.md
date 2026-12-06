# CHMOD(1)

## NAME

chmod - change the permissions of files

## SYNOPSIS

    chmod [-R] MODE FILE...

## DESCRIPTION

**chmod** sets the permission bits of each FILE to MODE. Only a file's
owner and root may change them. A symbolic link named on the command
line is followed, and the file it points to is changed; a symbolic
link met inside a directory with -R is passed over.

MODE is an octal number or a list of symbolic clauses.

An octal MODE, up to 07777, replaces the bits: 4000 set-user-ID, 2000
set-group-ID, 1000 sticky, then read (4), write (2) and execute (1)
for the owner, the group and others, one octal digit each (`755` is
`rwxr-xr-x`).

A symbolic clause is WHO, an operator and PERMS, and clauses are
separated by commas:

- WHO is any of `u` (the owner), `g` (the group), `o` (others) and `a`
  (all three). Without WHO the clause is for all three, less the bits
  of the umask.
- The operator `+` adds PERMS, `-` takes them away, and `=` sets them
  and clears the rest of WHO's bits.
- PERMS is any of `r`, `w`, `x`, `X` (execute, if the file is a
  directory or someone may execute it already), `s` (set-user-ID or
  set-group-ID) and `t` (sticky); or one of `u`, `g` or `o`, to copy
  that class's bits.

## OPTIONS

- **-R**: change directories' contents too, recursively. A directory
  is changed before its contents.

A MODE such as `-w` or `-x` is taken as a mode, not as an option.

## EXIT STATUS

0, or 1 when a file could not be changed.

## EXAMPLES

    chmod 644 notes.txt         # rw-r--r--
    chmod +x script.sh          # executable, as the umask allows
    chmod go-w,o+r file
    chmod -R u=rwX,go=rX dir    # x only on directories and programs

## STANDARDS

POSIX chmod, with nothing added or left out.

## SEE ALSO

chown(1), chgrp(1), ls(1), chmod(2), umask(2)
