#ifndef _SYS_SOCKET_H
#define _SYS_SOCKET_H
/* sockets (os/kernel/net.c; docs/NET.md). Socket data is bytes, one
 * byte (0..255) per char, on the network; a unix-domain socket
 * (AF_UNIX, <sys/un.h>) carries any char, as a pipe does. Addresses
 * are words (netinet/in.h). */
#include <sys/types.h>
typedef long socklen_t;
typedef int sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char ss_data[124]; };   /* sockaddr_un fits */
#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_LOCAL AF_UNIX
#define AF_INET 2
#define AF_INET6 10
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define PF_UNSPEC AF_UNSPEC
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_UNIX
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_NONBLOCK 2048
#define SOCK_CLOEXEC 0
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_TYPE 3                       /* get: SOCK_STREAM, SOCK_DGRAM, SOCK_RAW */
#define SO_ERROR 4                      /* get: the pending error (a connect's), then 0 */
#define SO_BROADCAST 6
#define SO_SNDBUF 7                     /* the send buffer's size in bytes */
#define SO_RCVBUF 8                     /* the receive buffer's size in bytes */
#define SO_KEEPALIVE 9                  /* TCP keepalive probes (netinet/tcp.h's TCP_KEEP*) */
#define SO_LINGER 13
#define SO_PEERCRED 17
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_ACCEPTCONN 30                /* get: 1 for a listening socket */
#define MSG_PEEK 2
#define MSG_TRUNC 32                    /* recv on a datagram socket: its whole length, though cut */
#define MSG_DONTWAIT 64
#define MSG_NOSIGNAL 16384
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define SOMAXCONN 8
struct linger { int l_onoff, l_linger; };
struct ucred { pid_t pid; uid_t uid; gid_t gid; };      /* SO_PEERCRED */
int socket(int family, int type, int proto);
int bind(int fd, const struct sockaddr *a, socklen_t alen);
int connect(int fd, const struct sockaddr *a, socklen_t alen);
int listen(int fd, int backlog);
int accept(int fd, struct sockaddr *a, socklen_t *alen);
ssize_t send(int fd, const void *buf, size_t n, int flags);
ssize_t recv(int fd, void *buf, size_t n, int flags);
ssize_t sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *a, socklen_t alen);
ssize_t recvfrom(int fd, void *buf, size_t n, int flags, struct sockaddr *a, socklen_t *alen);
int shutdown(int fd, int how);
int setsockopt(int fd, int level, int name, const void *val, socklen_t len);
int getsockopt(int fd, int level, int name, void *val, socklen_t *len);
int getsockname(int fd, struct sockaddr *a, socklen_t *alen);
int getpeername(int fd, struct sockaddr *a, socklen_t *alen);
int socketpair(int family, int type, int proto, int sv[2]);
int getpeereid(int fd, uid_t *uid, gid_t *gid);
#endif
