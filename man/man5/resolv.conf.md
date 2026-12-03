# RESOLV.CONF(5)

## NAME

resolv.conf - the DNS servers

## SYNOPSIS

    /etc/resolv.conf

    nameserver ADDRESS

## DESCRIPTION

When a name is not in /etc/hosts (hosts(5)), libc's resolver asks DNS:
an A query over UDP to each `nameserver` of this file in turn, up to
three of them, three tries a second apart. Lines that do not start
with `nameserver` are ignored. Without the file, or without a
nameserver line, it asks 10.0.2.3, the emulator's DNS, which forwards
to the host's.

## FILES

- /etc/resolv.conf

## EXAMPLES

    nameserver 10.0.2.3

## STANDARDS

The nameserver lines of other systems; `search`, `domain` and
`options` are not read, so a name is looked up as it is written.
There are no AAAA queries.

## SEE ALSO

hosts(5), ping(1), wget(1), ifconfig(8)
