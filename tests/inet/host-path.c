/* The real gateway and inet4 exchange Ethernet frames using fake host sockets. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../emulator/src/slirp/slirp.h"

extern void guest_start(long addr, long gw_ip, const uint8_t *mac, const uint8_t *gw_mac);
extern void guest_frame_in(uint8_t *f, int n);
extern void guest_udp_send(long dst, int port, uint8_t *data, long n);
extern long guest_udp_recv(uint8_t *data, long n, int peek);
extern void guest_tcp_start(long dst, int port);
extern void guest_tcp_connected(void);
extern long guest_tcp_recv(uint8_t *data, long n);
extern void guest_stop(void);

enum { UDP_FD = 7, TCP_FD, UDP_PORT = 57519, TCP_PORT = 55912,
       UDP_SIZE = 20000, BULK_SIZE = 4 * 1024 * 1024 };
static const uint8_t gw_mac[] = {0x52, 0x55, 0x0a, 0, 2, 2};
static const uint8_t guest_mac[] = {0x52, 0x54, 0, 0x12, 0x34, 0x56};

static struct queue {
    struct frame { int len; uint8_t data[FRAME_MAX]; } frames[256];
    int count;
} upstream, downstream;

static int udp_sndbuf = 9216, udp_echo_ready, udp_send_error;
static uint8_t echo[UDP_SIZE];
static size_t streamed;
static int stream_eof;
/* Fixed monotonic time chosen to reproduce the captured gateway ISS. */
static double now = 3501847.114;

void require_failed(const char *expr, int line)
{
    fprintf(stderr, "host-inet4.c:%d: %s\n", line, expr);
    abort();
}

static void enqueue(struct queue *q, const uint8_t *f, int n)
{
    assert(q->count < 256 && n <= FRAME_MAX);
    struct frame *slot = &q->frames[q->count++];
    slot->len = n;
    memcpy(slot->data, f, n);
}

void guest_frame_out(const uint8_t *f, int n) { enqueue(&upstream, f, n); }
static void gateway_frame_out(void *ctx, const uint8_t *f, int n)
{
    (void)ctx;
    enqueue(&downstream, f, n);
}

static void to_gateway(Slirp *s)
{
    for (int i = 0; i < upstream.count; i++)
        slirp_input(s, upstream.frames[i].data, upstream.frames[i].len);
    upstream.count = 0;
}

static void to_guest(void)
{
    for (int i = 0; i < downstream.count; i++)
        guest_frame_in(downstream.frames[i].data, downstream.frames[i].len);
    downstream.count = 0;
}

double host_now_ms(void) { return now; }
int host_dns(uint32_t *ip) { (void)ip; return 0; }
int sock_open(int type, int proto) { assert(!proto); return type == SOCK_DGRAM ? UDP_FD : TCP_FD; }
void sock_nonblock(int fd) { assert(fd == UDP_FD || fd == TCP_FD); }
void sock_close(int fd) { assert(fd == UDP_FD || fd == TCP_FD); }
int sock_accept(int fd) { (void)fd; abort(); }
int sock_again(void) { return errno == EAGAIN; }
int sock_connecting(void) { return errno == EINPROGRESS; }

static void check_loopback(const struct sockaddr *a, host_socklen len, int port)
{
    assert(len == sizeof(struct sockaddr_in));
    const struct sockaddr_in *v4 = (const struct sockaddr_in *)a;
    assert(v4->sin_family == AF_INET && ntohl(v4->sin_addr.s_addr) == LOOP_IP);
    assert(ntohs(v4->sin_port) == port);
}

int fake_connect(int fd, const struct sockaddr *a, host_socklen len)
{
    assert(fd == TCP_FD);
    check_loopback(a, len, TCP_PORT);
    errno = EINPROGRESS;
    return -1;
}

int fake_getsockopt(int fd, int level, int name, void *val, host_socklen *len)
{
    assert(level == SOL_SOCKET && *len == sizeof(int));
    assert((fd == UDP_FD && name == SO_SNDBUF) || (fd == TCP_FD && name == SO_ERROR));
    *(int *)val = fd == UDP_FD ? udp_sndbuf : 0;
    return 0;
}

int fake_setsockopt(int fd, int level, int opt, const void *val, host_socklen len)
{
    assert(fd == UDP_FD && level == SOL_SOCKET && opt == SO_SNDBUF && len == sizeof(int));
    udp_sndbuf = *(const int *)val;
    return 0;
}

ssize_t fake_sendto(int fd, const void *data, size_t n, int flags,
                    const struct sockaddr *to, host_socklen len)
{
    assert(fd == UDP_FD && !flags && n == sizeof echo && !udp_echo_ready);
    check_loopback(to, len, UDP_PORT);
    const uint8_t *bytes = data;
    for (size_t i = 0; i < n; i++) assert(bytes[i] == i % 251);
    if (n > (size_t)udp_sndbuf) {
        udp_send_error = errno = EMSGSIZE;
        return -1;
    }
    memcpy(echo, data, n);
    udp_echo_ready = 1;
    return n;
}

ssize_t fake_recvfrom(int fd, void *data, size_t n, int flags,
                      struct sockaddr *from, host_socklen *len)
{
    assert(fd == UDP_FD && !flags && *len == sizeof(struct sockaddr_in));
    if (!udp_echo_ready) { errno = EAGAIN; return -1; }
    assert(n >= sizeof echo);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(LOOP_IP);
    a.sin_port = htons(UDP_PORT);
    memcpy(from, &a, sizeof a);
    memcpy(data, echo, sizeof echo);
    udp_echo_ready = 0;
    return sizeof echo;
}

ssize_t fake_recv(int fd, void *data, size_t n, int flags)
{
    assert(fd == TCP_FD && !flags);
    uint8_t *bytes = data;
    if (n > BULK_SIZE - streamed) n = BULK_SIZE - streamed;
    if (!n) stream_eof = 1;
    for (size_t i = 0; i < n; i++) bytes[i] = (streamed + i) % 251;
    streamed += n;
    return n;
}

int fake_shutdown(int fd, int how) { assert(fd == TCP_FD && how == SHUT_WR); return 0; }

static void ready(Slirp *s, int fd, short event)
{
    int timeout;
    struct pollfd p[2];
    int n = slirp_fds(s, p, 2, &timeout);
    for (int i = 0; i < n; i++)
        if (p[i].fd == fd) {
            assert(p[i].events & event);
            p[i].revents = event;
            slirp_poll(s, p, n);
            return;
        }
    fprintf(stderr, "missing gateway poll entry for fd %d, event %d\n", fd, event);
    tcp_dump(s, stderr);
    abort();
}

static void check_fragments(const struct queue *q)
{
    assert(q->count == 14);
    for (int i = 0; i < q->count; i++) {
        const uint8_t *ip = q->frames[i].data + 14;
        int last = i == q->count - 1;
        assert(get16(ip + 2) == (last ? 788 : 1500));
        assert(get16(ip + 6) == i * 185 + (last ? 0 : 8192));
    }
}

static void udp_round_trip(Slirp *s)
{
    uint8_t data[UDP_SIZE];
    for (int i = 0; i < UDP_SIZE; i++) data[i] = i % 251;
    guest_udp_send(GW_IP, UDP_PORT, data, sizeof data);
    check_fragments(&upstream);
    /* The generated request train matches every byte of the capture
     * including Ethernet, offsets, checksums, and the UDP payload. */
    uint64_t hash = UINT64_C(14695981039346656037);
    for (int i = 0; i < upstream.count; i++)
        for (int j = 0; j < upstream.frames[i].len; j++)
            hash = (hash ^ upstream.frames[i].data[j]) * UINT64_C(1099511628211);
    assert(hash == UINT64_C(0x81b8378aded04e20));
    to_gateway(s);
    assert(!udp_send_error && "the host rejected the reassembled datagram");
    assert(udp_echo_ready);
    ready(s, UDP_FD, POLLIN);
    check_fragments(&downstream);
    to_guest();
    memset(data, 0, sizeof data);
    assert(guest_udp_recv(data, 17, 1) == 17);
    assert(guest_udp_recv(data, sizeof data, 0) == sizeof data);
    for (int i = 0; i < UDP_SIZE; i++) assert(data[i] == i % 251);
    puts("ok   captured UDP request and reassembled echo through gateway and inet4");
}

static void check_frame(const struct queue *q, const char *hex)
{
    assert(q->count == 1);
    const struct frame *f = &q->frames[0];
    assert(strlen(hex) == 2 * (size_t)f->len);
    for (int i = 0; i < f->len; i++) {
        char octet[] = {hex[i * 2], hex[i * 2 + 1], 0};
        assert(f->data[i] == strtoul(octet, NULL, 16));
    }
}

static void tcp_download(Slirp *s)
{
    /* The bulk connection never opened in the capture. Reproduce its
     * successful HTTP handshake, then stream the bulk test's bytes. */
    guest_tcp_start(GW_IP, TCP_PORT);
    check_frame(&upstream, "52550a00020252540012345608004500003002364000400620820a00020f0a000202"
                           "c002da6862ebe546000000007002ffff89700000020405b401030301");
    to_gateway(s);
    s->ipid = 0x113;
    ready(s, TCP_FD, POLLOUT);
    check_frame(&downstream, "52540012345652550a00020208004500003001130000400661a50a0002020a00020f"
                             "da68c0021939fcf262ebe5477012ffff73330000020405b401030301");
    to_guest();
    guest_tcp_connected();
    check_frame(&upstream, "52550a00020252540012345608004500002802374000400620890a00020f0a000202"
                           "c002da6862ebe5471939fcf35010ffff9ef80000000000000000");
    to_gateway(s);

    size_t received = 0;
    while (received < BULK_SIZE) {
        ready(s, TCP_FD, POLLIN);
        size_t flight = 0;
        for (int i = 0; i < downstream.count; i++)
            flight += get16(downstream.frames[i].data + 16) - 40;
        if (!received) assert(flight == 131070); /* the guest advertised 65535 << 1 */
        assert(flight > 0 && flight <= BULK_SIZE - received);
        now += 100; /* let the whole flight queue before returning ACKs */
        to_guest();
        to_gateway(s);
        size_t drained = 0;
        while (drained < flight) {
            uint8_t data[8192];
            long n = guest_tcp_recv(data, sizeof data);
            assert(n > 0 && (size_t)n <= flight - drained);
            for (long i = 0; i < n; i++) assert(data[i] == (received + drained + i) % 251);
            drained += n;
        }
        received += drained;
        to_gateway(s);
    }
    if (!stream_eof) ready(s, TCP_FD, POLLIN); /* host EOF becomes guest FIN */
    to_guest();
    to_gateway(s);
    uint8_t byte;
    assert(guest_tcp_recv(&byte, 1) == 0);
    puts("ok   captured TCP handshake, 131070-byte first flight and 4 MiB through inet4");
}

int main(void)
{
    Slirp *s = slirp_new(gateway_frame_out, NULL, NULL, 0);
    assert(s);
    guest_start(GUEST_IP, GW_IP, guest_mac, gw_mac);
    udp_round_trip(s);
    tcp_download(s);
    guest_stop();
    to_gateway(s);
    slirp_free(s);
    return 0;
}
