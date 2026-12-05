# MV(1)

## NAME

mv - move or rename files

## SYNOPSIS

    mv [-f] SOURCE TARGET
    mv [-f] SOURCE... DIR

## DESCRIPTION

**mv** renames SOURCE to TARGET, or, when the last argument is a
directory, moves each SOURCE into DIR under its own last name. With
more than two arguments the last one must be a directory.

An existing TARGET is replaced without a question. When SOURCE and
the target are on different file systems, where a rename cannot be
done, **mv** copies SOURCE (a directory with all it holds; symbolic
links are copied as links, and modes, owners and times are kept) and
then removes the original, which it does only when the copy succeeded.

## OPTIONS

- **-f**: accepted and ignored: **mv** never asks.

## EXIT STATUS

0 when every SOURCE was moved, 1 when one was not.

## EXAMPLES

    mv draft.txt final.txt
    mv *.c src/
    mv /tmp/build /home/me/build

## STANDARDS

POSIX mv, without -i (ask before replacing a file), and without the
question POSIX asks for when the target is not writable and the input
is a terminal: mv always replaces.

## SEE ALSO

cp(1), rm(1), ln(1), rename(2)
