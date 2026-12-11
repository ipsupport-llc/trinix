#ifndef _NETINET_TCP_H
#define _NETINET_TCP_H
/* TCP socket options (setsockopt(IPPROTO_TCP, ...)) */
#define TCP_NODELAY 1                  /* no delay for small segments: trinix's TCP never waits */
#define TCP_MAXSEG 2                   /* the largest segment: get the connection's, set a cap */
#define TCP_KEEPIDLE 4                 /* seconds idle before the first keepalive probe */
#define TCP_KEEPINTVL 5                /* seconds between probes */
#define TCP_KEEPCNT 6                  /* probes unanswered before the connection is dropped */
#endif
