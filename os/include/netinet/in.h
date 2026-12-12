#ifndef _NETINET_IN_H
#define _NETINET_IN_H
/* Internet addresses, as POSIX has them: sin_port and sin_addr.s_addr
 * are in network byte order (htons, htonl; INADDR_* and IN_* take host
 * order). An address in host order is the number a.b.c.d = a*2^24 +
 * b*2^16 + c*2^8 + d. On riscv64 network order is big endian, so the
 * hton and ntoh calls swap bytes; on trivm, which has no bytes, host
 * order is network order and they do nothing (<endian.h>). */
#include <sys/socket.h>
#include <stdint.h>
#include <endian.h>
typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in {
    sa_family_t sin_family;
    in_port_t sin_port;                 /* network order */
    struct in_addr sin_addr;            /* network order */
    unsigned char sin_zero[8];
};
struct in6_addr { unsigned char s6_addr[16]; };
extern const struct in6_addr in6addr_any, in6addr_loopback;   /* :: and ::1 (no IPv6 sockets yet) */
#define IN6ADDR_ANY_INIT { { 0 } }
#define IN6ADDR_LOOPBACK_INIT { { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 } }
/* the kinds of IPv6 address (POSIX), by their octets */
#define __IN6_B(a, i) (((const struct in6_addr *)(a))->s6_addr[i])
#define __IN6_ZERO(a, n) __in6_zero((const struct in6_addr *)(a), (n))
static inline int __in6_zero(const struct in6_addr *a, int n) { for (int i = 0; i < n; i++) if (a->s6_addr[i]) return 0; return 1; }
#define IN6_IS_ADDR_UNSPECIFIED(a) __IN6_ZERO(a, 16)
#define IN6_IS_ADDR_LOOPBACK(a) (__IN6_ZERO(a, 15) && __IN6_B(a, 15) == 1)
#define IN6_IS_ADDR_MULTICAST(a) (__IN6_B(a, 0) == 0xff)
#define IN6_IS_ADDR_LINKLOCAL(a) (__IN6_B(a, 0) == 0xfe && (__IN6_B(a, 1) & 0xc0) == 0x80)
#define IN6_IS_ADDR_SITELOCAL(a) (__IN6_B(a, 0) == 0xfe && (__IN6_B(a, 1) & 0xc0) == 0xc0)
#define IN6_IS_ADDR_V4MAPPED(a) (__IN6_ZERO(a, 10) && __IN6_B(a, 10) == 0xff && __IN6_B(a, 11) == 0xff)
#define IN6_IS_ADDR_V4COMPAT(a) (__IN6_ZERO(a, 12) && !IN6_IS_ADDR_UNSPECIFIED(a) && !IN6_IS_ADDR_LOOPBACK(a))
#define IN6_IS_ADDR_MC_NODELOCAL(a) (IN6_IS_ADDR_MULTICAST(a) && (__IN6_B(a, 1) & 0xf) == 1)
#define IN6_IS_ADDR_MC_LINKLOCAL(a) (IN6_IS_ADDR_MULTICAST(a) && (__IN6_B(a, 1) & 0xf) == 2)
#define IN6_IS_ADDR_MC_SITELOCAL(a) (IN6_IS_ADDR_MULTICAST(a) && (__IN6_B(a, 1) & 0xf) == 5)
#define IN6_IS_ADDR_MC_ORGLOCAL(a) (IN6_IS_ADDR_MULTICAST(a) && (__IN6_B(a, 1) & 0xf) == 8)
#define IN6_IS_ADDR_MC_GLOBAL(a) (IN6_IS_ADDR_MULTICAST(a) && (__IN6_B(a, 1) & 0xf) == 0xe)
#define IN6_ARE_ADDR_EQUAL(a, b) (memcmp((a), (b), 16) == 0)
struct sockaddr_in6 { sa_family_t sin6_family; in_port_t sin6_port; long sin6_flowinfo;
                      struct in6_addr sin6_addr; long sin6_scope_id; };
#define INADDR_ANY ((in_addr_t)0)
#define INADDR_LOOPBACK ((in_addr_t)2130706433U)
#define INADDR_BROADCAST ((in_addr_t)4294967295U)
#define INADDR_NONE ((in_addr_t)4294967295U)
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
#define IP_TOS 1                        /* setsockopt(IPPROTO_IP): the TOS byte, 0-255 */
#define IP_TTL 2                        /* the time to live, 1-255 */
#define IPPORT_RESERVED 1024
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#define htons(x) htobe16(x)
#define htonl(x) htobe32(x)
#define ntohs(x) be16toh(x)
#define ntohl(x) be32toh(x)
#define IN_LOOPBACK(a) ((a) / 16777216 == 127)
#endif
