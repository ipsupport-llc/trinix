# LINK(1)

## NAME

link - make a hard link

## SYNOPSIS

    link FILE NAME

## DESCRIPTION

**link** makes NAME a new name for the existing FILE by calling
link(2), and nothing more: no options, no checks and no directory as
NAME. ln(1) is the command for everyday use.

FILE must not be a directory, and NAME must not exist; both must be
on the same file system. A symbolic FILE is followed: NAME is a link
to the file it points to.

## EXIT STATUS

0, or 1 when the link could not be made.

## EXAMPLES

    link notes.txt notes-old.txt

## STANDARDS

POSIX link.

## SEE ALSO

ln(1), unlink(1), link(2)
