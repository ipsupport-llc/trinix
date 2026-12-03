# RMDIR(1)

## NAME

rmdir - remove empty directories

## SYNOPSIS

    rmdir [-p] DIR...

## DESCRIPTION

**rmdir** removes each DIR, which must be empty.

## OPTIONS

- **-p**: after removing DIR, remove each of the directories named
  in the path above it too, from the last one up (`rmdir -p a/b/c`
  removes `a/b/c`, `a/b` and `a`), stopping at the first that cannot
  be removed.

## EXIT STATUS

0 when every directory was removed, 1 when one was not.

## EXAMPLES

    rmdir empty
    rmdir -p src/old/tmp

## STANDARDS

POSIX rmdir, with -p.

## SEE ALSO

mkdir(1), rm(1)
