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
(resolv.conf(5)) only when neither the file nor the names below have
it. The first line that has the name wins.

A new disk has only

    127.0.0.1   localhost

(a development build adds `10.0.2.2 mirror.trinixos.com`, the mock
mirror ./trinix.sh serves; a release's disk has no such line).

Three names the resolver answers itself when the file does not have
them, so they are right on any network: the machine's own name
(hostname(1), /etc/hostname) is 127.0.0.1, and `gateway` and `host`
are the default route's gateway (route(8)). Behind the emulator's
gateway or QEMU's that is 10.0.2.2, which reaches the host computer;
on a board or a VM on a bridge it is the network's router. A line in
/etc/hosts for one of them wins over the answer.

## FILES

- /etc/hosts

## STANDARDS

The format of other Unix systems; IPv6 addresses are not read (trinix
has IPv4 only). An install keeps the file once it exists.

## SEE ALSO

resolv.conf(5), ping(1), nc(1), ifconfig(8)
