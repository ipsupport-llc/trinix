# UNLINK(1)

## NAME

unlink - remove one file by calling unlink

## SYNOPSIS

    unlink FILE

## DESCRIPTION

**unlink** removes the directory entry FILE with the unlink(2) call
and nothing else: it takes exactly one FILE, has no options, asks no
questions and does not remove directories.

## EXIT STATUS

0 when FILE was removed, 1 when it was not.

## EXAMPLES

    unlink /tmp/lock

## STANDARDS

POSIX unlink.

## SEE ALSO

rm(1), link(1), unlink(2)
