# GETIFADDRS(3)

## NAME

getifaddrs, freeifaddrs - the network interfaces and their addresses

## SYNOPSIS

    #include <sys/socket.h>
    #include <ifaddrs.h>

    int getifaddrs(struct ifaddrs **out);
    void freeifaddrs(struct ifaddrs *ifa);

## DESCRIPTION

**getifaddrs** allocates a list of the machine's network interfaces.
Each `struct ifaddrs` names one interface in `ifa_name`, gives its
flags in `ifa_flags` (IFF_UP, IFF_BROADCAST, IFF_LOOPBACK, IFF_RUNNING)
and its IPv4 address and netmask, when it has them, in `ifa_addr` and
`ifa_netmask` as `struct sockaddr_in`. Broadcast and destination
addresses and `ifa_data` are null; trinix's interfaces do not keep
them separately. `ifa_next` links the entries.

The list is one allocation an entry. **freeifaddrs** frees it.

## RETURN VALUE

**getifaddrs** returns 0 and stores the list, possibly empty, in
`*out`. On failure it returns -1 and sets `errno`.

## STANDARDS

POSIX does not standardize this interface; it follows the BSD and
Linux interface of the same name. trinix enumerates interfaces by
index with SIOCGIFNAME; an interface with no IPv4 address is in the
list with `ifa_addr` null.

## SEE ALSO

if_nametoindex(3), ifconfig(8), ioctl(2)
