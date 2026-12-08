#ifndef _NETINET_IP_H
#define _NETINET_IP_H
/* IPv4 header values; the socket options IP_TOS and IP_TTL are in
 * <netinet/in.h>, as on Linux */
#include <netinet/in.h>
#define IPTOS_LOWDELAY 0x10
#define IPTOS_THROUGHPUT 0x08
#define IPTOS_DSCP_AF21 0x48
#define IPTOS_DSCP_CS1 0x20
#endif
