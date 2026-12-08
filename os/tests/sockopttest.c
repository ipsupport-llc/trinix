/* sockopttest - socket options and SO_REUSEADDR's binds over loopback
 * (suites inet and rv64inet): each option set and read back in the
 * caller's type, an unknown one refused, SO_ERROR of a refused
 * non-blocking connect, SO_LINGER 0 as a reset, SO_RCVTIMEO, and the
 * binds a server needs to listen again on a port whose connections
 * live on (TCP), or to share a port with its connected socket (UDP,
 * whose datagrams then go to the socket connected to their sender). */
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define LOOP 2130706433L       /* 127.0.0.1 */

static int failures;
#define CHECK(x, msg) do { \
    if (!(x)) { printf("not ok %d: %s (line %d, errno %d)\n", ++failures, msg, __LINE__, errno); } \
} while (0)

static void address(struct sockaddr_in *a, int port)
{
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_addr.s_addr = htonl((in_addr_t)LOOP);
    a->sin_port = htons((in_port_t)port);
}

static int bound(int type, int port, int reuse)    /* a socket bound to port, or -1 (errno) */
{
    int s = socket(AF_INET, type, 0), one = 1;
    if (s < 0) return -1;
    if (reuse && setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0) { close(s); return -1; }
    struct sockaddr_in a;
    address(&a, port);
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
        int e = errno;
        close(s);
        errno = e;
        return -1;
    }
    return s;
}

static int geti(int s, int level, int opt)
{
    int v = -12345;
    socklen_t n = sizeof v;
    if (getsockopt(s, level, opt, &v, &n) < 0 || n != sizeof v) return -12345;
    return v;
}

static void test_options(void)
{
    int t = socket(AF_INET, SOCK_STREAM, 0), u = socket(AF_INET, SOCK_DGRAM, 0), v;
    CHECK(t >= 0 && u >= 0, "sockets");
    CHECK(geti(t, SOL_SOCKET, SO_TYPE) == SOCK_STREAM, "SO_TYPE of a TCP socket");
    CHECK(geti(u, SOL_SOCKET, SO_TYPE) == SOCK_DGRAM, "SO_TYPE of a UDP socket");
    v = 1;
    CHECK(setsockopt(t, IPPROTO_TCP, TCP_NODELAY, &v, sizeof v) == 0 && geti(t, IPPROTO_TCP, TCP_NODELAY) == 1,
          "TCP_NODELAY");
    CHECK(setsockopt(t, SOL_SOCKET, SO_KEEPALIVE, &v, sizeof v) == 0 && geti(t, SOL_SOCKET, SO_KEEPALIVE) == 1,
          "SO_KEEPALIVE");
    v = 5;
    CHECK(setsockopt(t, IPPROTO_TCP, TCP_KEEPIDLE, &v, sizeof v) == 0 && geti(t, IPPROTO_TCP, TCP_KEEPIDLE) == 5,
          "TCP_KEEPIDLE");
    v = 7;
    CHECK(setsockopt(u, IPPROTO_IP, IP_TTL, &v, sizeof v) == 0 && geti(u, IPPROTO_IP, IP_TTL) == 7, "IP_TTL");
    v = 0x10;
    CHECK(setsockopt(u, IPPROTO_IP, IP_TOS, &v, sizeof v) == 0 && geti(u, IPPROTO_IP, IP_TOS) == 0x10, "IP_TOS");
    v = 1;
    CHECK(setsockopt(t, SOL_SOCKET, SO_REUSEADDR, &v, sizeof v) == 0 && geti(t, SOL_SOCKET, SO_REUSEADDR) == 1,
          "SO_REUSEADDR");
    struct linger l = {1, 0}, g = {-1, -1};
    socklen_t n = sizeof g;
    CHECK(setsockopt(t, SOL_SOCKET, SO_LINGER, &l, sizeof l) == 0 &&
          getsockopt(t, SOL_SOCKET, SO_LINGER, &g, &n) == 0 && g.l_onoff == 1 && g.l_linger == 0, "SO_LINGER");
    l.l_onoff = 0;
    n = sizeof g;
    CHECK(setsockopt(t, SOL_SOCKET, SO_LINGER, &l, sizeof l) == 0 &&
          getsockopt(t, SOL_SOCKET, SO_LINGER, &g, &n) == 0 && g.l_onoff == 0, "SO_LINGER off");
    errno = 0;
    CHECK(setsockopt(t, SOL_SOCKET, 9999, &v, sizeof v) < 0 && errno == ENOPROTOOPT, "an unknown option");
    errno = 0;
    CHECK(geti(t, SOL_SOCKET, SO_ERROR) == 0, "SO_ERROR with no error");
    close(t);
    close(u);
}

static void test_so_error(void)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    struct sockaddr_in a;
    address(&a, 1);                              /* nothing listens on port 1 */
    int r = connect(s, (struct sockaddr *)&a, sizeof a);
    CHECK(r == 0 || errno == EINPROGRESS || errno == ECONNREFUSED, "non-blocking connect");
    if (r < 0 && errno == EINPROGRESS) {
        struct pollfd p = {s, POLLOUT, 0};
        poll(&p, 1, 5000);
    }
    if (!(r < 0 && errno == ECONNREFUSED)) {
        CHECK(geti(s, SOL_SOCKET, SO_ERROR) == ECONNREFUSED, "SO_ERROR says the connect was refused");
        CHECK(geti(s, SOL_SOCKET, SO_ERROR) == 0, "SO_ERROR is cleared by reading it");
    }
    close(s);
}

static void test_linger_reset(void)
{
    int l = bound(SOCK_STREAM, 7811, 1);
    CHECK(l >= 0 && listen(l, 1) == 0, "listen for the linger test");
    int c = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    address(&a, 7811);
    CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0, "connect for the linger test");
    int s = accept(l, 0, 0);
    CHECK(s >= 0, "accept for the linger test");
    struct linger z = {1, 0};
    setsockopt(s, SOL_SOCKET, SO_LINGER, &z, sizeof z);
    close(s);                                    /* a RST, not a FIN */
    char b[4];
    errno = 0;
    long n = read(c, b, sizeof b);
    CHECK(n < 0 && errno == ECONNRESET, "SO_LINGER 0: the peer sees a reset");
    close(c);
    close(l);
}

static void test_rcvtimeo(void)
{
    int u = bound(SOCK_DGRAM, 7812, 0);
    struct timeval tv = {0, 200000};
    CHECK(u >= 0 && setsockopt(u, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0, "SO_RCVTIMEO");
    struct timeval g = {9, 9};
    socklen_t n = sizeof g;
    CHECK(getsockopt(u, SOL_SOCKET, SO_RCVTIMEO, &g, &n) == 0 && g.tv_sec == 0 && g.tv_usec == 200000,
          "SO_RCVTIMEO read back");
    struct timeval t0, t1;
    gettimeofday(&t0, 0);
    char b[4];
    errno = 0;
    long r = recv(u, b, sizeof b, 0);
    gettimeofday(&t1, 0);
    long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_usec - t0.tv_usec) / 1000;
    CHECK(r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && ms >= 150 && ms < 5000,
          "a receive times out after SO_RCVTIMEO");
    close(u);
}

static void test_tcp_reuse(void)
{
    int l = bound(SOCK_STREAM, 7813, 1);
    CHECK(l >= 0 && listen(l, 1) == 0, "listen on 7813");
    int c = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    address(&a, 7813);
    CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0, "connect to 7813");
    int s = accept(l, 0, 0);
    CHECK(s >= 0, "accept on 7813");
    errno = 0;
    CHECK(bound(SOCK_STREAM, 7813, 1) < 0 && errno == EADDRINUSE, "a listening port is taken even with SO_REUSEADDR");
    close(l);                                    /* the accepted connection stays */
    errno = 0;
    CHECK(bound(SOCK_STREAM, 7813, 0) < 0 && errno == EADDRINUSE, "a connection's port is taken without SO_REUSEADDR");
    int l2 = bound(SOCK_STREAM, 7813, 1);
    CHECK(l2 >= 0 && listen(l2, 1) == 0, "with SO_REUSEADDR a server listens again beside its connection");
    CHECK(write(s, "ab", 2) == 2, "the old connection still sends");
    char b[4] = {0};
    CHECK(read(c, b, sizeof b) == 2 && b[0] == 'a', "and its peer receives");
    int c2 = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(connect(c2, (struct sockaddr *)&a, sizeof a) == 0, "a new connection to the new listener");
    int s2 = l2 >= 0 ? accept(l2, 0, 0) : -1;
    CHECK(s2 >= 0, "the new listener accepts it");
    close(s2);
    close(c2);
    close(l2);
    close(s);
    close(c);
}

static void test_udp_reuse(void)
{
    int u1 = bound(SOCK_DGRAM, 7814, 1);
    CHECK(u1 >= 0, "UDP bind with SO_REUSEADDR");
    int u2 = bound(SOCK_DGRAM, 7814, 1);
    CHECK(u2 >= 0, "a second UDP socket on the port, both with SO_REUSEADDR");
    errno = 0;
    CHECK(bound(SOCK_DGRAM, 7814, 0) < 0 && errno == EADDRINUSE, "a third without it is refused");
    int p1 = bound(SOCK_DGRAM, 7815, 0), p2 = bound(SOCK_DGRAM, 7816, 0);
    struct sockaddr_in a, to;
    address(&a, 7815);
    CHECK(u2 >= 0 && connect(u2, (struct sockaddr *)&a, sizeof a) == 0, "connect the second to 7815");
    address(&to, 7814);
    sendto(p1, "c", 1, 0, (struct sockaddr *)&to, sizeof to);
    sendto(p2, "u", 1, 0, (struct sockaddr *)&to, sizeof to);
    char b[4];
    struct timeval tv = {2, 0};
    setsockopt(u1, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(u2, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    b[0] = 0;
    CHECK(recv(u2, b, sizeof b, 0) == 1 && b[0] == 'c', "the connected socket gets its peer's datagram");
    b[0] = 0;
    CHECK(recv(u1, b, sizeof b, 0) == 1 && b[0] == 'u', "the unconnected one gets the other's");
    close(p1);
    close(p2);
    close(u1);
    close(u2);
}

int main(void)
{
    test_options();
    test_so_error();
    test_linger_reset();
    test_rcvtimeo();
    test_tcp_reuse();
    test_udp_reuse();
    if (failures) {
        printf("sockopttest: %d failure(s)\n", failures);
        return 1;
    }
    printf("sockopttest: ok\n");
    return 0;
}
