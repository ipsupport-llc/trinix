# DHCLIENT(8)

## NAME

dhclient - acquire, maintain, or release an IPv4 DHCP lease

## SYNOPSIS

    dhclient INTERFACE
    dhclient -r INTERFACE

## DESCRIPTION

Run **dhclient** as root. It brings up INTERFACE and requests an IPv4
lease using DHCPDISCOVER, DHCPOFFER, DHCPREQUEST and DHCPACK. The
initial acquisition retries and returns an error if it times out. A
successful start installs the address, subnet mask, first router and
up to three DNS servers supplied by the lease.

The client then detaches and uses T1 and T2 to renew with the original
server and, if necessary, rebind with any server. It clears an
expired or refused lease and tries to get a new one. It logs changes
and failures to syslog. Before syslogd(8) starts, the records appear
in dmesg(8).

Trinix has one system-wide default route and resolver file. A lease
with a router sets the default route. Applying a lease replaces
/etc/resolv.conf.

## OPTIONS

- **-r** asks the running client to send DHCPRELEASE and exit,
  clearing its address and lease settings. It succeeds if no client
  is running for that interface.

## EXIT STATUS

0 on success, 1 if the client could not obtain or apply a lease or
carry out the request, 2 for incorrect usage.

## FILES

- /etc/resolv.conf holds the DNS servers supplied by the lease.
- /etc/rc.conf holds per-interface startup policy.
- /var/run/dhclient.INTERFACE.lock is held by the running client.
- /var/run/dhclient.INTERFACE.sock accepts local release requests.

## EXAMPLES

    dhclient eth0
    ifconfig eth0
    dhclient -r eth0

## STANDARDS

The IPv4 protocol and options follow RFC 2131 and RFC 2132. The
command is outside POSIX. Leases are kept in memory.

## SEE ALSO

ifconfig(8), rc(8), rc.conf(5), route(8), syslogd(8)
