# CHOWN(1)

## NAME

chown - change the owner and group of files

## SYNOPSIS

    chown [-h] [-R [-H | -L | -P]] OWNER[:[GROUP]] FILE...
    chown [-h] [-R [-H | -L | -P]] :GROUP FILE...

## DESCRIPTION

**chown** gives each FILE the owner OWNER and, when given, the group
GROUP. OWNER and GROUP are names from /etc/passwd and /etc/group, or
numbers. `OWNER:` with nothing after the colon changes the owner
only; `:GROUP` changes the group only.

## OPTIONS

- **-h**: change a symbolic link named on the command line rather than
  the file it points to (see STANDARDS).
- **-R**, **-r**: change the contents of directories too, recursively.
- **-H**: with -R, follow symbolic links named on the command line.
- **-L**: with -R, follow every symbolic link.
- **-P**: with -R, follow no symbolic link (the default).

## EXIT STATUS

0, or 1 when a file could not be changed or an owner or group is
unknown.

## FILES

- `/etc/passwd`: the user names.
- `/etc/group`: the group names.

## EXAMPLES

    chown ann notes.txt
    chown ann:staff notes.txt
    chown -R www /var/www

## STANDARDS

POSIX chown; -r is an extension.

On trinix only root may change an owner or a group, even to the
present values, and the change clears the set-user-ID and
set-group-ID bits. A symbolic link has no owner of its own here: the
change always reaches the file it points to, so -h and -P act like
-L for links.

## SEE ALSO

chgrp(1), chmod(1), ls(1), chown(2), passwd(5), group(5)
