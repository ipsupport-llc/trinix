# DHCPD.CONF(5)

## NAME

dhcpd.conf - the networks dhcpd serves

## SYNOPSIS

/etc/dhcpd.conf

## DESCRIPTION

The file names the subnets dhcpd(8) serves, in a subset of OpenBSD's
(and ISC's) syntax. Statements end in `;`, blocks are in braces, `#`
starts a comment, and a string is in double quotes. An interface is
served by the subnet that holds its address with its netmask.

    subnet ADDRESS netmask MASK {
        range FIRST LAST;
        option routers ADDRESS;
        option domain-name-servers ADDRESS, ...;
        option domain-name "NAME";
        default-lease-time SECONDS;
        host NAME {
            hardware ethernet XX:XX:XX:XX:XX:XX;
            fixed-address ADDRESS;
        }
    }

- **range**: the addresses handed out, inside the subnet and not its
  network or broadcast address. A subnet with hosts only needs none.
- **option routers**: the default router (default: the address of the
  interface dhcpd answers on).
- **option domain-name-servers**: up to three name servers (default:
  this router with `dhcpd -r`, else those of /etc/resolv.conf).
- **option domain-name**: the clients' domain.
- **default-lease-time**: the lease time, 60 seconds to a year
  (default 3600).
- **host**: a machine that always gets the same address, known by its
  hardware address; the fixed address must be in the subnet and is
  best kept out of the range.

Up to 8 subnets with 32 hosts each. `dhcpd -n` checks the file and
names the line of an error.

## EXAMPLES

    subnet 192.168.77.0 netmask 255.255.255.0 {
        range 192.168.77.100 192.168.77.199;
        option domain-name "home.lan";
        default-lease-time 7200;
        host printer {
            hardware ethernet 00:11:22:33:44:55;
            fixed-address 192.168.77.10;
        }
    }

## SEE ALSO

dhcpd(8), dnsfwd(8), rc.conf(5)
