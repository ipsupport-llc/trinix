/* slirp.h - the user-mode gateway behind the NIC (docs/NET.md).
 * It knows nothing of the VM: Ethernet frames come in through
 * slirp_input, go out through a callback, and the host sockets it owns
 * are waited on by the caller (slirp_fds, poll(), slirp_poll). The
 * caller serializes every call with one lock. */
#ifndef SLIRP_H
#define SLIRP_H

#include <stdio.h>
#include "../host.h"            /* sockets and poll, on every host */
#include <stdint.h>

#define IP4(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define GUEST_IP  IP4(10, 0, 2, 15)
#define GW_IP     IP4(10, 0, 2, 2)
#define DNS_IP    IP4(10, 0, 2, 3)
#define LOOP_IP   IP4(127, 0, 0, 1)
#define FRAME_MAX 1514
#define FRAME_MIN 60
#define MSS       1460              /* the gateway's, and the cap on the guest's */

typedef void (*slirp_out_fn)(void *ctx, const uint8_t *frame, int len);
typedef struct Slirp Slirp;

/* fwd: nfwd pairs (hostport, guestport); a hostport of 0 becomes the
 * free port chosen. NULL if a forward cannot listen. */
Slirp *slirp_new(slirp_out_fn out, void *ctx, int *fwd, int nfwd);
void   slirp_free(Slirp *s);
/* a frame from the guest; returns 1 if the poll set or a timer changed */
int    slirp_input(Slirp *s, const uint8_t *f, int len);
/* fill pfd (at most max) and the poll timeout in ms; returns the count */
int    slirp_fds(Slirp *s, struct pollfd *pfd, int max, int *timeout_ms);
/* after poll(): the same pfd array, then the timers */
void   slirp_poll(Slirp *s, struct pollfd *pfd, int n);

/* ---- shared by slirp.c and tcp.c ---- */

typedef struct Tcp Tcp;
typedef struct Udp Udp;
typedef struct Lsn Lsn;

enum { K_UDP = 1, K_ICMP, K_TCP, K_LSN };     /* what a poll slot belongs to */

struct Slirp {
    slirp_out_fn out;
    void    *ctx;
    uint8_t  gmac[6];               /* the guest's MAC, learned */
    uint32_t dns;                   /* the host's resolver, 0 = none */
    uint32_t lease_seconds;          /* zero disables the built-in DHCP service */
    double   lease_until;
    uint16_t dnsport, ipid, eport;  /* eport: next source port of a forward */
    struct ip4_frag *reass;          /* guest IPv4 fragments */
    Udp     *udp;                   /* UDP and ICMP mappings */
    Tcp     *tcp;
    Lsn     *lsn;
    void   **pobj;                  /* the owners of the slots of the last slirp_fds */
    int     *pkind, pmax;
    int      changed;
};

static inline uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static inline void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

double   slirp_now(void);                                   /* ms, monotonic */
uint32_t csum_add(uint32_t sum, const uint8_t *p, int n);
uint16_t csum_fold(uint32_t sum);
uint32_t csum_pseudo(uint32_t src, uint32_t dst, int proto, int len);
/* Send an IPv4 datagram to the guest, setting the payload's checksum. */
void     ip_out(Slirp *s, uint32_t src, uint32_t dst, int proto, uint8_t *pl, int len);
/* the host address that a guest destination stands for */
void     host_addr(Slirp *s, uint32_t ip, uint16_t port, void *sockaddr_in);

void dhcp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *msg, int n);

void tcp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *seg, int len);
int  tcp_listen(Slirp *s, int hostport, int guestport);   /* the port, or 0 */
int  tcp_fds(Slirp *s, struct pollfd *pfd, int max, int n, double *next);
void tcp_event(Slirp *s, void *obj, int kind, int revents);
void tcp_timers(Slirp *s, double now);
void tcp_free_all(Slirp *s);
void tcp_dump(Slirp *s, FILE *f);    /* each connection's state, a line */

#endif
