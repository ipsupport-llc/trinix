# RM(1)

## NAME

rm - remove files

## SYNOPSIS

    rm [-f] [-iRr] FILE...

## DESCRIPTION

**rm** removes each FILE. A symbolic link is removed itself, not what
it points to. A directory is removed only with **-r**, and then with
all it holds.

Without **-f**, when the standard input is a terminal and a FILE (other
than a symbolic link) is not writable, **rm** asks `remove file
'FILE'?` and removes it only on an answer starting with `y` or `Y`.

**rm** refuses to remove `.`, `..` (as the last part of a path) and
the root directory, and says so once.

## OPTIONS

- **-f**: ask nothing and say nothing about files that do not exist or
  cannot be removed; with no FILE, do nothing and succeed. It wins over
  -i, wherever it stands.
- **-i**: ask before removing each file.
- **-r**, **-R**: remove directories with everything in them.

## EXIT STATUS

0 when every FILE was removed (or -f was given and the errors were
ignored), 1 otherwise.

## EXAMPLES

    rm old.txt *.o
    rm -r build
    rm -f /tmp/lock

## STANDARDS

POSIX rm, with -f, -i, -R and -r. POSIX makes the last of -f and -i
count; here -f always does.

## SEE ALSO

rmdir(1), unlink(1), mv(1), unlink(2)
