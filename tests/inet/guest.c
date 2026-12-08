/* Large datagrams and a checked bulk download, on either guest machine. */
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

#define UDP_SIZE 20000
#define BULK_SIZE (4L * 1024 * 1024)
#define UDP_MAX 32740

static unsigned char data[UDP_MAX];

static void address(struct sockaddr_in *a, long ip, int port)
{
    a->sin_family = AF_INET;
    a->sin_addr.s_addr = htonl((in_addr_t)ip);
    a->sin_port = htons((in_port_t)port);
}

static int open_socket(int type)
{
    int fd = socket(AF_INET, type, 0);
    struct timeval tv = {30, 0};
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) < 0) {
        perror("socket");
        exit(1);
    }
    return fd;
}

static int datagram(long ip, int port, long n, int local)
{
    struct sockaddr_in a = {0};
    address(&a, ip, port);
    int fd = open_socket(SOCK_DGRAM), rx = fd;
    if (local) {
        rx = open_socket(SOCK_DGRAM);
        if (bind(rx, (struct sockaddr *)&a, sizeof a) < 0) return 1;
    }
    for (long i = 0; i < n; i++) data[i] = i % 251;
    if (sendto(fd, data, n, 0, (struct sockaddr *)&a, sizeof a) != n ||
        recv(rx, data, 17, MSG_PEEK) != 17 ||
        recv(rx, data, sizeof data, 0) != n) {
        perror("UDP round trip");
        return 1;
    }
    for (long i = 0; i < n; i++) if (data[i] != i % 251) return 1;
    close(fd);
    if (local) close(rx);
    return 0;
}

static int gateway_echo(void)
{
    struct sockaddr_in a = {0};
    struct timeval tv = {10, 0};
    long size = UDP_SIZE;
    address(&a, 167772674, 0);
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) < 0) return 1;
    for (long i = 0; i < size; i++) data[i] = i % 251;
    data[0] = 8;
    data[1] = data[2] = data[3] = 0;
    long sum = 0;
    for (long i = 0; i < size; i += 2) sum += data[i] * 256 + data[i + 1];
    sum = sum / 65536 + sum % 65536;
    sum = 65535 - (sum / 65536 + sum % 65536);
    data[2] = sum / 256;
    data[3] = sum % 256;
    if (sendto(fd, data, size, 0, (struct sockaddr *)&a, sizeof a) != size ||
        recv(fd, data, sizeof data, 0) != size + 20 || data[20] != 0 || data[21] != 0) {
        perror("ICMP round trip");
        return 1;
    }
    for (long i = 4; i < size; i++) if (data[i + 20] != i % 251) return 1;
    close(fd);
    return 0;
}

static int read_bulk(int fd, long size)
{
    long done = 0;
    while (done < size) {
        long k = recv(fd, data, sizeof data, 0);
        if (k <= 0 || k > size - done) return 1;
        for (long i = 0; i < k; i++) if (data[i] != (done + i) % 251) return 1;
        done += k;
    }
    return recv(fd, data, 1, 0) != 0;
}

static int dial(struct sockaddr_in *a)
{
    int fd = open_socket(SOCK_STREAM);
    if (connect(fd, (struct sockaddr *)a, sizeof *a) < 0) {
        perror("TCP connect");
        close(fd);
        return -1;
    }
    return fd;
}

static int bulk(int port)
{
    struct sockaddr_in a = {0};
    address(&a, 167772674, port);                 /* 10.0.2.2 */
    int fd = dial(&a);
    if (fd < 0) return 1;
    int result = read_bulk(fd, BULK_SIZE);
    close(fd);
    return result;
}

static int local_tcp(void)
{
    struct sockaddr_in a = {0};
    address(&a, 2130706433, 17779);
    int listener = open_socket(SOCK_STREAM);
    if (bind(listener, (struct sockaddr *)&a, sizeof a) < 0 || listen(listener, 1) < 0) return 1;
    long size = 512 * 1024;
    int child = fork();
    if (child < 0) return 1;
    if (!child) {
        close(listener);
        int fd = dial(&a);
        if (fd < 0) _exit(1);
        for (long off = 0; off < size;) {
            long n = size - off;
            if (n > sizeof data) n = sizeof data;
            for (long i = 0; i < n; i++) data[i] = (off + i) % 251;
            long sent = send(fd, data, n, 0);
            if (sent <= 0) _exit(1);
            off += sent;
        }
        close(fd);
        _exit(0);
    }
    int fd = accept(listener, 0, 0), status = 0;
    close(listener);
    if (fd < 0) return 1;
    int result = read_bulk(fd, size);
    close(fd);
    if (waitpid(child, &status, 0) != child || status) return 1;
    return result;
}

int main(int argc, char **argv)
{
    if (datagram(2130706433, 17778, UDP_MAX, 1)) return 1;
    puts("FRAG-LO-OK");
    if (argc == 1) {
        if (local_tcp()) return 1;
        puts("TCP-LO-OK");
        if (gateway_echo()) return 1;
        puts("FRAG-ICMP-OK");
        return 0;
    }
    if (argc != 3) return 1;
    int udp_failed = datagram(167772674, atoi(argv[1]), UDP_SIZE, 0);
    if (!udp_failed) puts("FRAG-UDP-OK");
    int tcp_failed = bulk(atoi(argv[2]));
    if (!tcp_failed) puts("BULK-OK");
    return udp_failed || tcp_failed;
}
