# IF_NAMETOINDEX(3)

## NAME

if_nametoindex, if_indextoname - a network interface's name and index

## SYNOPSIS

    #include <net/if.h>

    unsigned int if_nametoindex(const char *name);
    char *if_indextoname(unsigned int index, char *name);

## DESCRIPTION

**if_nametoindex** returns the index of the interface named *name*, or
0 when there is none. **if_indextoname** writes the name of the
interface *index* into *name*, which must have room for IFNAMSIZ
characters, and returns *name*, or null when there is none.

Interface indexes are small positive numbers; index 1 is the loopback
device.

## STANDARDS

POSIX.1-2008. trinix has no `if_nameindex`; use getifaddrs(3) for the
list of interfaces.

## SEE ALSO

getifaddrs(3), ifconfig(8), ioctl(2)
