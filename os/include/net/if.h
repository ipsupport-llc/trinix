#ifndef _NET_IF_H
#define _NET_IF_H
/* network interfaces: ioctls on any socket (os/kernel/net.c) */
#define IFNAMSIZ 16
#define IFF_UP 1
#define IFF_BROADCAST 2
#define IFF_POINTOPOINT 16
#define IFF_LOOPBACK 8
#define IFF_RUNNING 64
#define SIOCGIFNAME 0x8910
#define SIOCGIFFLAGS 0x8913
#define SIOCSIFFLAGS 0x8914
#define SIOCGIFADDR 0x8915
#define SIOCSIFADDR 0x8916
#define SIOCGIFNETMASK 0x891b
#define SIOCSIFNETMASK 0x891c
#define SIOCGIFMTU 0x8921
#define SIOCGIFHWADDR 0x8927
#define SIOCGIFINDEX 0x8933
#define SIOCGIFSTATS 0x89F0            /* trinix: rx packets, bytes, dropped; tx packets, bytes, errors */
#define SIOCSRTGW 0x89F1               /* trinix: the default gateway (v[0]) */
#define SIOCGRTGW 0x89F2
#define SIOCGSOCKTAB 0x89F3            /* trinix: socket v[0] of the family: proto, state, laddr, lport, raddr, rport, rq, sq */
#define SIOCDHCP     0x89F4            /* root UDP socket: bind IF and port 68 for DHCP */
#define FIONBIO 0x5421
/* a name, then words: index, flags, an address, a MAC (6 words), counters */
struct ifreq { char ifr_name[IFNAMSIZ]; long ifr_v[8]; };
unsigned int if_nametoindex(const char *name);
char *if_indextoname(unsigned int index, char *name);
#define ifr_ifindex ifr_v[0]
#define ifr_flags ifr_v[0]
#define ifr_mtu ifr_v[0]
#endif
