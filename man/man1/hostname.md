# HOSTNAME(1)

## NAME

hostname - print or set the name of the machine

## SYNOPSIS

    hostname [NAME]

## DESCRIPTION

Without NAME, **hostname** prints the name of the machine. With NAME
it sets it, which only root may do.

On trinix the name is the kernel's, kernel.hostname, which sysctl(8)
shows as well. Setting it also writes NAME to /etc/hostname, from
which the next boot takes it. When the kernel's name cannot be read, it comes
from /etc/hostname, and is `trinix` when that file is missing too.

## EXIT STATUS

0, or 1 when the name could not be set or read, or for a wrong
command line.

## FILES

- `/etc/hostname`: the name kept for the next boot.
- `/proc/sys/kernel/hostname`: the kernel's name.

## EXAMPLES

    hostname
    hostname build1

## STANDARDS

Not in POSIX, which has only uname -n for the name.

## SEE ALSO

uname(1), sysctl(8)
