/* net.h - the network core, as drivers and address families see it
 * (docs/NET.md "The kernel side").
 *
 * The core knows nothing about any protocol. Drivers register network
 * devices and hand received frames to net_rx; families (inet4.ko, one
 * day inet6.ko) register the ethertypes they take and the socket
 * operations for their sockets. Frames and socket data are bytes,
 * 0..255, as u8 (one a tryte on trivm); socket addresses stay char.
 */
#ifndef NET_H
#define NET_H

#define NNETDEV   4
#define NPROTO    8
#define NFAMILY   4
#define ETH_HLEN  14
#define ETH_MAXFRAME 1514
/* On a byte machine running trinix (not trivm, not a host build of
 * this code for tests) lo carries 32 KiB frames, the largest datagram
 * inet4 sends (IP4_MAX), so a TCP segment over it is 32 KiB less its
 * headers (half the segments, ACKs and wakeups of 16 KiB), and a
 * socket call moves up to 64 KiB at once; trivm
 * keeps Ethernet's frames and a page. */
#if defined(__trinix__) && (defined(__riscv) || defined(__x86_64__))
#define NET_BYTES 1
#define NET_MAXFRAME (32768 + ETH_HLEN)    /* the largest frame any device carries (lo's: inet4's IP4_MAX) */
#define NET_SOCKBUF 65536                   /* bytes a send or receive call moves at once */
#else
#define NET_MAXFRAME ETH_MAXFRAME
#define NET_SOCKBUF PAGE
#endif

typedef unsigned char u8;      /* a byte on the wire */

/* socket families and types (the values Linux uses) */
#define AF_UNIX   1
#define AF_INET   2
#define AF_INET6  10
#define SOCK_STREAM 1
#define SOCK_DGRAM  2
#define SOCK_RAW    3
#define SOCK_NONBLOCK 2048
#define MSG_PEEK  2
#define SOL_SOCKET_ 1
/* SOL_SOCKET options, as <sys/socket.h> numbers them (Linux's) */
#define SO_REUSEADDR_ 2
#define SO_TYPE_ 3
#define SO_ERROR_ 4
#define SO_BROADCAST_ 6
#define SO_SNDBUF_ 7
#define SO_RCVBUF_ 8
#define SO_KEEPALIVE_ 9
#define SO_LINGER_ 13
#define SO_PEERCRED_ 17
#define SO_RCVTIMEO_ 20
#define SO_SNDTIMEO_ 21
#define SO_ACCEPTCONN_ 30
#define SUN_PATH  108                                  /* sockaddr_un's sun_path */
#define SOCKADDR_MAX (WORD + SUN_PATH + 8)             /* the longest address the core copies */

/* errors of the network (the values Linux uses) */
#define ENOTSOCK 88
#define EDESTADDRREQ 89
#define EMSGSIZE 90
#define EPROTOTYPE 91
#define ENOPROTOOPT 92
#define EPROTONOSUPPORT 93
#define EOPNOTSUPP 95
#define EAFNOSUPPORT 97
#define EADDRINUSE 98
#define EADDRNOTAVAIL 99
#define ENETDOWN 100
#define ENETUNREACH 101
#define ECONNABORTED 103
#define ECONNRESET 104
#define ENOBUFS 105
#define EISCONN 106
#define ENOTCONN 107
#define ETIMEDOUT 110
#define ECONNREFUSED 111
#define EHOSTUNREACH 113
#define EALREADY 114
#define EINPROGRESS 115
#define ENODEV 19

/* ioctls on any socket that the core answers itself (device level);
 * the rest go to the socket's family */
#define SIOCGIFNAME   0x8910     /* struct ifreq: index -> name */
#define SIOCGIFFLAGS  0x8913
#define SIOCSIFFLAGS  0x8914
#define SIOCGIFMTU    0x8921
#define SIOCGIFHWADDR 0x8927
#define SIOCGIFINDEX  0x8933     /* name -> index */
#define SIOCGIFSTATS  0x89F0     /* trinix: the counters, 6 words */
#define FIONBIO       0x5421
#define FIONREAD      0x541B
#define IFF_UP        1
#define IFF_LOOPBACK  8
#define IFF_RUNNING   64

/* struct ifreq as the user passes it: a name, then a union of words */
struct ifreq { char name[16]; long v[8]; };

/* Equal ranks cannot nest, including any pair of ring locks. */
#define NET_SOCKET 10
#define NET_INDEX 20
#define NET_PF 30
#define NET_ARP 70
#define NET_RING 80
#define NET_CAPTURE 90
#define NET_RX(d) net_take(&(d)->rx_lock, NET_RING)
#define NET_TX(d) net_take(&(d)->tx_lock, NET_RING)

struct netdev {
    long rx_lock, tx_lock;
    char name[8];
    u8 mac[6];
    int mtu, up, index, flags;
    long (*xmit)(struct netdev *d, u8 *frame, long len);
    void (*setpromisc)(struct netdev *d, int on);
    int promisc;
    long rx_packets, rx_bytes, tx_packets, tx_bytes, rx_dropped, tx_errors;
    long tx_dropped;                   /* the driver's queue was full (a slower link out) */
    int nocarrier;                     /* a driver that follows its link: 1 while it is down (no RUNNING) */
    int offload;                       /* NETDEV_TXCSUM: the device fills in IPv4 TCP/UDP checksums */
};
#define NETDEV_TXCSUM 1

struct socket;
struct sockbuf;
struct sockops {
    u8 *dgbuf[NCPU];                                 /* private to the calling hart */
    long dgmax;                                       /* its capacity, in bytes */
    int (*create)(struct socket *s);                   /* type/proto are set */
    int (*bind)(struct socket *s, char *addr, long alen);
    int (*connect)(struct socket *s, char *addr, long alen);
    int (*listen)(struct socket *s, int backlog);
    int (*accept)(struct socket *s, struct socket *ns);
    long (*send)(struct socket *s, u8 *buf, long n, char *addr, long alen);
    long (*recv)(struct socket *s, u8 *buf, long n, char *addr, long *alen, long flags);
    /* optional, a stream socket on a byte machine: the family moves the
     * caller's pinned pages to and from its own buffers itself, without
     * the core's bounce buffer (a copy less each way) */
    long (*send_user)(struct socket *s, struct sockbuf *u, long n);
    long (*recv_user)(struct socket *s, struct sockbuf *u, long n, long flags);
    long (*poll)(struct socket *s);                    /* POLLIN/POLLOUT/POLLHUP/POLLERR */
    int (*shutdown)(struct socket *s, int how);
    void (*close)(struct socket *s);
    int (*getname)(struct socket *s, char *addr, long *alen, int peer);
    long (*ioctl)(struct socket *s, long req, long va);
    int (*setopt)(struct socket *s, long level, long name, long val);
    int (*getopt)(struct socket *s, long level, long name, long *v, long *n);   /* v: n words */
    int (*pair)(struct socket *a, struct socket *b);   /* socketpair() */
    void (*tick)(void);                                /* every TICK_MS on hart 0 */
    void (*flush)(void);                               /* after each socket call and each batch a driver
                                                        * received: deliver what is queued */
};

/* the core's half of a socket; pcb is the family's half */
struct netwait { long next, lock; };
void net_wake(struct netwait *w);
void net_check(char *where);
#define NET_HELD(where) net_check(where)

struct socket {
    struct netwait wait;                               /* first: the sleep channel */
    int used, family, type, proto, nonblock, connecting;
    int rdshut, wrshut;
    struct sockops *ops;
    void *pcb;
    long rcvtimeo, sndtimeo;                           /* ms, 0 = for ever */
    int reuseaddr, broadcast;                          /* SO_REUSEADDR, SO_BROADCAST as set */
    long linger;                                       /* SO_LINGER: 0 off (a zeroed socket), else 1 + seconds */
    int jid;                                           /* the jail that made it, 0 the host (netstat) */
    int busy, closing;                                 /* BKL: data calls and pending last close */
    long events;                                       /* socket lock: changed since EAGAIN? */
};

/* drivers */
int netdev_register(struct netdev *d);                 /* the ifindex, 1.. */
/* Hart 0 checks links under the BKL, then polls without it. */
int netdev_register_polled(struct netdev *d, void (*poll)(void), void (*links)(void));
void netdev_unregister(struct netdev *d);
struct netdev *netdev_get(int ifindex);
void net_rx(struct netdev *d, u8 *frame, long len);
extern int rx_checks[NCPU], rx_changes[NCPU];
#define net_rx_csum rx_checks[arch_hartid()]
#define net_rx_wrote rx_changes[arch_hartid()]
                 /* set around net_rx: the device found the TCP/UDP checksum good */
                /* a protocol changed net_rx's frame in place (forwarding, pf):
                                           a device that reuses the buffer must write its cache lines back */
void net_rx_done(void);
void netdev_links(void);
void netdev_poll(void);
void lo_drain(void);
int lo_pending(void);

/* bpf.c: /dev/bpf and the capture tap */
struct file;
int bpf_open(struct file *f);
void bpf_close(struct file *f);
long bpf_read(struct file *f, long va, long n);
long bpf_write(struct file *f, long va, long n);
long bpf_ioctl(struct file *f, long req, long va);
void bpf_tap(struct netdev *d, u8 *frame, long len, int outgoing);
void bpf_unregister_netdev(struct netdev *d);

/* families */
int net_register_proto(long ethertype, void (*rx)(int ifindex, u8 *frame, long len));
void net_unregister_proto(long ethertype);
int net_register_family(int family, struct sockops *ops);
int net_unregister_family(int family);                 /* -EBUSY while sockets are open */
long net_xmit(int ifindex, u8 *frame, long len);     /* a whole frame */
long net_send_eth(int ifindex, u8 *dst, long ethertype, u8 *payload, long len);
long net_send_eth_room(int ifindex, u8 *dst, long ethertype, u8 *payload, long len);
u8 *lo_txbuf(void);                     /* net.c: build the next lo frame in its queue slot */
void lo_txdone(void);
void sock_lock(struct socket *s);
void sock_unlock(struct socket *s);
void sock_wakeup(struct socket *s);
long sock_block(struct socket *s, long timeo);
long sock_send(struct socket *s, long va, long n, char *addr, long alen);
long sock_recv(struct socket *s, long va, long n, long flags, long ava, long alenva);
int sock_putaddr(long va, long alenva, char *a, long alen);
/* Copy between pinned user pages and a socket-locked ring. */
long sock_ring_copy(struct sockbuf *u, u8 *ring, long cap, long at, long n, int out);
void net_flush(void);
void sock_close_now(struct socket *s);
struct socket *sock_new(int family, int type, int proto);   /* for accept queues */
extern long somaxconn;                                 /* net.core.somaxconn (the core applies it) */
extern long tcp_max_conns, tcp_conns;                  /* net.inet4.tcp.max_conns, .conns */
extern long ip_forwarding;                             /* net.inet4.ip.forwarding */
/* Loopback takes two slots per connection, plus listeners and TIME_WAIT.
 * Keep the directory small on the tryte machine. */
#ifdef __trivm__
#define TCP_MAX_CONNS_CAP 2187
#define TCP_DEFAULT_CONNS 1024
#else
#define TCP_MAX_CONNS_CAP 65536
#define TCP_DEFAULT_CONNS 8192
#endif
void sock_free(struct socket *s);

/* usock.c: AF_UNIX, in the kernel image */
void unix_init(void);
extern long unix_bufsize;                              /* net.unix.bufsize */

/* byte fields in frames: big endian, as on the wire */
long get16(const u8 *p);
long get32(u8 *p);
void put16(u8 *p, long v);
void put32(u8 *p, long v);
long net_csum(u8 *p, long n, long sum);             /* the Internet checksum, unfolded */
long net_csum_fold(long sum);

#endif
