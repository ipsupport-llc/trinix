# CHGRP(1)

## NAME

chgrp - change the group of files

## SYNOPSIS

    chgrp [-h] [-R [-H | -L | -P]] GROUP FILE...

## DESCRIPTION

**chgrp** gives each FILE the group GROUP, a name from /etc/group or a
number. The owner stays as it is.

## OPTIONS

- **-h**: change a symbolic link named on the command line rather than
  the file it points to (see STANDARDS).
- **-R**: change the contents of directories too, recursively.
- **-H**: with -R, follow symbolic links named on the command line.
- **-L**: with -R, follow every symbolic link.
- **-P**: with -R, follow no symbolic link (the default).

## EXIT STATUS

0, or 1 when a file could not be changed or GROUP is unknown.

## FILES

- `/etc/group`: the group names.

## EXAMPLES

    chgrp staff report.txt
    chgrp -R www /var/www

## STANDARDS

POSIX chgrp.

On trinix only root may change a group, even to one the owner belongs
to, and the change clears the set-user-ID and set-group-ID bits. A
symbolic link has no group of its own here: the change always reaches
the file it points to, so -h and -P act like -L for links.

## SEE ALSO

chown(1), chmod(1), ls(1), chown(2), group(5)
