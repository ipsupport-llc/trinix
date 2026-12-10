#ifndef _NETDB_H
#define _NETDB_H
/* names: /etc/hosts, then DNS to the nameserver in /etc/resolv.conf */
#include <netinet/in.h>
struct hostent { char *h_name; char **h_aliases; int h_addrtype, h_length; char **h_addr_list; };
#define h_addr h_addr_list[0]
struct netent { char *n_name; char **n_aliases; int n_addrtype; unsigned long n_net; };
struct protoent { char *p_name; char **p_aliases; int p_proto; };
struct servent { char *s_name; char **s_aliases; int s_port; char *s_proto; };
struct addrinfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    socklen_t ai_addrlen;
    struct sockaddr *ai_addr;
    char *ai_canonname;
    struct addrinfo *ai_next;
};
#define AI_PASSIVE 1
#define AI_CANONNAME 2
#define AI_NUMERICHOST 4
#define AI_NUMERICSERV 1024
#define NI_NUMERICHOST 1
#define NI_NUMERICSERV 2
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define EAI_AGAIN (-3)
#define EAI_FAIL (-4)
#define EAI_FAMILY (-6)
#define EAI_NONAME (-2)
#define EAI_SERVICE (-8)
#define EAI_MEMORY (-10)
#define EAI_SYSTEM (-11)
extern int h_errno;
#define HOST_NOT_FOUND 1
#define TRY_AGAIN 2
struct hostent *gethostbyaddr(const void *addr, socklen_t len, int family);
struct hostent *gethostbyname(const char *name);
int getaddrinfo(const char *host, const char *serv, const struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *ai);
const char *gai_strerror(int e);
int getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, socklen_t hlen,
                char *serv, socklen_t slen, int flags);
#endif
