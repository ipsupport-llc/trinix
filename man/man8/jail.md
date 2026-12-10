# JAIL(8)

## NAME

jail - make and remove jails

## SYNOPSIS

    jail -c [-f conf] param=value ... [command=prog [arg ...]]
    jail -c [-f conf] [name ...]
    jail -r [-f conf] name | jid | '*' ...

## DESCRIPTION

A jail is a directory tree that a group of processes takes as its
whole file system, with a name and a hostname of its own. Its processes
see and signal only each other, and its root is root for the jail's
files but not for the machine: it cannot load modules, make or open
devices other than its terminals, touch the disk, power off, read or
write the kernel log, change the network's interfaces or routes, open
raw sockets, raise limits or priorities past the host's, remount, or
make jails (jail(2) has the whole list). `..` never leaves the jail's
directory, through a chroot(2) inside it or a symbolic link. Make the
tree with mkjail(8).

**jail -c** with parameters makes one jail. With `command=`, the
program and its arguments run in the jail, jail waits for them and
exits with their status, and the jail goes when its last process does
(unless persist). Without a command the jail must be persist, or have
exec.start to start something that keeps it.

**jail -c** with names makes those jails from jail.conf(5), and with
neither names nor parameters every jail there. **jail -r** runs a
jail's exec.stop in it (from jail.conf), then removes it: SIGKILL to
every process in it, and it goes once they have. `'*'` is every jail.

Parameters:

- **name**: letters, digits, `-` and `_`, not all digits (default: the
  jid).
- **path**: the jail's directory, absolute, not `/`.
- **host.hostname**: what gethostname(3) and uname -n say in it
  (default: the name).
- **ip4**: `inherit` (the system's network, the default) or `disable`
  (no AF_INET sockets in it).
- **persist** (or **nopersist**): the jail stays with no process in it.
- **exec.start**, **exec.stop**: sh(1) command lines run in the jail as
  root after it is made and before it is removed.
- **command**: the rest of the line, a program to run in it.

Removing a jail does not remove its tree.

## OPTIONS

- **-c**: make jails.
- **-r**: remove jails.
- **-f** *conf*: read *conf* instead of /etc/jail.conf.

## EXIT STATUS

0; the command's status with `command=`; 1 when a jail could not be
made or removed, 2 for a wrong command line.

## FILES

- `/etc/jail.conf`: the jails made by name, jail.conf(5).

## EXAMPLES

    mkjail /jails/www
    jail -c name=www path=/jails/www host.hostname=www persist
    jexec www sh                    # a shell in it
    jls
    jail -r www

    jail -c path=/jails/www ip4=disable command=/bin/sh   # no network, gone when sh ends

## STANDARDS

FreeBSD's jail(8) in part: the parameters above (FreeBSD's names), no
ip4.addr, ip6, devfs or mount parameters, no -m (change) or -l, and no
nested jails.

## SEE ALSO

jail.conf(5), jls(8), jexec(8), mkjail(8), jail(2), chroot(2), service(8)
