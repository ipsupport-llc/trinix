# FIND(1)

## NAME

find - walk directory trees and act on the files found

## SYNOPSIS

    find [-H | -L] PATH... [EXPRESSION]

## DESCRIPTION

**find** walks each PATH and the directories below it and evaluates
EXPRESSION for every file, the PATHs themselves among them. The names
are given as PATH followed by the rest of the way down
(`./src/main.c`).

EXPRESSION is made of primaries, each true or false for a file,
joined by operators. Without one, or when it has no -print,
-print0, -exec or -ok, find prints the name of every file for which
the expression is true.

A number *N* in a primary means exactly N; `+`*N* more than N and
`-`*N* less than N.

## OPTIONS

- **-H**: follow symbolic links named as PATH.
- **-L**: follow every symbolic link.

Without either, symbolic links are not followed: find looks at the
links themselves.

## PRIMARIES

- **-name** *PATTERN*: the last part of the name matches PATTERN, a
  shell pattern (`*`, `?`, `[...]`); quote it from the shell.
- **-path** *PATTERN*: the whole name, as find prints it, matches.
- **-type** *C*: the file is of type C: `f` regular file, `d`
  directory, `l` symbolic link, `p` FIFO, `s` socket, `c` character
  device, `b` block device.
- **-perm** *MODE*: the permission bits are exactly MODE, octal or
  symbolic as in chmod(1). **-perm** `-`*MODE*: at least the bits of
  MODE are set.
- **-user** *NAME*: owned by NAME, a user name or number.
- **-group** *NAME*: of the group NAME, a name or number.
- **-nouser**, **-nogroup**: the owner or the group has no name in
  /etc/passwd or /etc/group.
- **-size** *N*: the size is N blocks of 512 bytes, rounded up;
  **-size** *N*`c`: N bytes.
- **-links** *N*: the file has N hard links.
- **-mtime** *N*: modified N days ago (whole days of 24 hours).
- **-atime** *N*, **-ctime** *N*: the same for the last access and the
  last status change.
- **-newer** *FILE*: modified more recently than FILE.
- **-print**: print the name and a newline; always true.
- **-print0**: print the name and a NUL; always true.
- **-exec** *COMMAND* `;`: run COMMAND with every `{}` in it replaced
  by the name; true when it exits with 0. The `;` must be quoted.
- **-exec** *COMMAND* `{} +`: collect the names and run COMMAND with
  as many of them at the end as fit; always true.
- **-ok** *COMMAND* `;`: as -exec, but first ask on the standard
  error and run COMMAND only after an answer starting with `y`.
- **-prune**: do not go down into this directory; always true.
- **-depth**: handle a directory's contents before the directory;
  always true.
- **-xdev**: do not go into other file systems; always true.

## OPERATORS

In order of binding, the tightest first:

- `(` *EXPRESSION* `)`: grouping (quote the parentheses).
- `!` *EXPRESSION*: true when EXPRESSION is false.
- *A* **-a** *B*, or *A* *B*: true when both are; B is not evaluated
  when A is false.
- *A* **-o** *B*: true when either is; B is not evaluated when A is
  true.

## EXIT STATUS

0, or 1 when a file could not be examined or a command run by
`-exec ... {} +` failed.

## EXAMPLES

    find . -name '*.c'
    find /var/log -type f -mtime +7 -exec rm {} \;
    find . -name .git -prune -o -type f -print
    find /home -user ann -size +100 -print
    find . -type f -print0 | xargs -0 wc -l
    find src -name '*.h' -exec grep -l tryte {} +

## STANDARDS

POSIX find, and -print0. There is no -mindepth, -maxdepth, -iname,
-regex or -delete.

-ok counts as true when the command fails and false when it succeeds,
the reverse of -exec.

On trinix a file keeps one time, so -atime and -ctime test the
modification time. On trivm sizes are in trytes.

## SEE ALSO

xargs(1), ls(1), du(1), grep(1), chmod(1), sh(1)
