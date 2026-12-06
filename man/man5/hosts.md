# HOSTS(5)

## NAME

hosts - names of hosts and their addresses

## SYNOPSIS

    /etc/hosts

    ADDRESS NAME [NAME...]

## DESCRIPTION

/etc/hosts gives IPv4 addresses to names. Each line has an address in
dotted form and one or more names, separated by spaces or tabs; `#`
starts a comment. The resolver of libc (gethostbyname, getaddrinfo)
looks a name up here first, without regard to case, and asks DNS
(resolv.conf(5)) only when the file does not have it. The first line
that has the name wins.

A new disk has

    127.0.0.1   localhost
    10.0.2.2    gateway host
    10.0.2.15   trinix

10.0.2.2 is the emulator's gateway, which reaches the host computer;
10.0.2.15 is the address trinix has on the emulated network.

## FILES

- /etc/hosts

## STANDARDS

The format of other Unix systems; IPv6 addresses are not read (trinix
has IPv4 only). An install keeps the file once it exists.

## SEE ALSO

resolv.conf(5), ping(1), nc(1), ifconfig(8)
