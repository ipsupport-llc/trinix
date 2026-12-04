# MKNOD(8)

## NAME

mknod - make a device file or a named pipe

## SYNOPSIS

    mknod [-m MODE] NAME b | c | u MAJOR MINOR
    mknod [-m MODE] NAME p

## DESCRIPTION

**mknod** makes the file NAME: a block device (`b`), a character
device (`c`, or `u`, which is the same), with the device number made
of MAJOR and MINOR (MAJOR times 256 plus MINOR), or a named pipe
(`p`), which takes no numbers. The file's mode is MODE, else 666, less
the umask.

On trinix (mknod(2)) anyone may make a named pipe, and root a
character device, whose MINOR must be below 81; trinix has no block
devices, so `b` fails with `Invalid argument`. The device files in
/dev (console(4), null(4), zero(4), random(4), disk(4), tty(4) and the
pty(4) pairs) are made when the disk image is built, with the same
numbers.

## OPTIONS

- **-m** *MODE*: the mode of the new file, in octal or symbolic form
  as chmod(1) takes it.

## EXIT STATUS

0 when the file was made; 1 when it was not, or for a wrong command
line.

## EXAMPLES

    mknod /dev/null2 c 2 0
    mknod /tmp/pipe p

## STANDARDS

POSIX has the mknod() function but no mknod command (its utility for
named pipes is mkfifo(1)). This is sbase's mknod (suckless.org, MIT
license), built unchanged.

## SEE ALSO

mknod(2), mkfifo(1), chmod(1), ls(1), console(4), null(4), disk(4)
