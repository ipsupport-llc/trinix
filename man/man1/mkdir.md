# MKDIR(1)

## NAME

mkdir - make directories

## SYNOPSIS

    mkdir [-p] [-m MODE] DIR...

## DESCRIPTION

**mkdir** makes each DIR. Without **-m** a new directory gets the
permissions 0777 less the bits of the file mode creation mask
(umask, see sh(1)).

## OPTIONS

- **-p**: make the directories on the way to DIR that do not exist
  yet, and say nothing when DIR is already a directory. The
  directories made on the way get the mode the umask allows, with
  write and search for the owner always kept; only DIR itself gets
  MODE. A path that exists but is not a directory is an error.
- **-m** *MODE*: the permissions of the new directory, in octal
  (`755`) or symbolic (`u=rwx,go=rx`, `a-w`) as chmod(1) takes them;
  a symbolic mode starts from 0777, and the umask limits only the
  parts that name no user class (`-m +t`).

## EXIT STATUS

0 when every DIR was made (or, with -p, was already there), 1 when one
was not.

## EXAMPLES

    mkdir notes
    mkdir -p src/lib/util
    mkdir -m 700 private

## STANDARDS

POSIX mkdir, with -p and -m. trinix adds nothing.

## SEE ALSO

rmdir(1), chmod(1), mkdir(2), umask(2)
