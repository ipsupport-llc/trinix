#ifndef _NETINET_IN_H
#define _NETINET_IN_H
/* Internet addresses. An IPv4 address is a number, a.b.c.d =
 * a*2^24 + b*2^16 + c*2^8 + d, and a port is a number: host and network
 * order are the same on trinix, so the hton and ntoh calls do nothing. */
#include <sys/socket.h>
typedef long in_addr_t;
typedef int in_port_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in { sa_family_t sin_family; in_port_t sin_port; struct in_addr sin_addr; };
struct in6_addr { unsigned char s6_addr[16]; };
struct sockaddr_in6 { sa_family_t sin6_family; in_port_t sin6_port; long sin6_flowinfo;
                      struct in6_addr sin6_addr; long sin6_scope_id; };
#define INADDR_ANY 0
#define INADDR_LOOPBACK 2130706433
#define INADDR_BROADCAST 4294967295
#define INADDR_NONE (-1)
#define IN_CLASSA_NET 0xff000000
#define IN_CLASSB_NET 0xffff0000
#define IN_CLASSC_NET 0xffffff00
#define IN_CLASSA(i) (((unsigned long)(i) & 0x80000000) == 0)
#define IN_CLASSB(i) (((unsigned long)(i) & 0xc0000000) == 0x80000000)
#define IN_CLASSC(i) (((unsigned long)(i) & 0xe0000000) == 0xc0000000)
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41
#define IPPROTO_RAW 255
#define IPPORT_RESERVED 1024
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#define htons(x) (x)
#define htonl(x) (x)
#define ntohs(x) (x)
#define ntohl(x) (x)
#define IN_LOOPBACK(a) ((a) / 16777216 == 127)
#endif
