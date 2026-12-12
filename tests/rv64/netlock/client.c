/* Twelve streams and two datagram sockets. One outstanding echo per
 * client, so a missed notification cannot be rescued by a later write.
 * The harness imposes the only deadline, outside the guest. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/wait.h>
#include <poll.h>
#include <fcntl.h>

#define CLIENTS 14
static char data[8192], reply[8192];

static int exchange(int id, int port)
{
    int udp = id >= 12;
    int fd = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(id % 2 ? 0x0a000302 : 0x0a000202);
    addr.sin_port = htons(port);
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr)) return 1;
    int q = kqueue();
    struct kevent change, event;
    EV_SET(&change, fd, EVFILT_READ, EV_ADD, 0, 0, 0);
    if (q < 0 || kevent(q, &change, 1, 0, 0, 0)) return 2;
    char path[32];
    sprintf(path, "/tmp/in%d", id);
    int in = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    sprintf(path, "/tmp/out%d", id);
    int out = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    for (int j = 0; j < 96; j++) {
        int n = udp ? 997 : j % 2 ? 31 : sizeof data;
        for (int i = 0; i < n; i++) data[i] = (char)(i * 43 + j * 3 + id * 17);
        if (write(in, data, n) != n) return 3;
        for (int k = 0; k < n;) {
            int r = j % 2 ? write(fd, data+k, n-k) : send(fd, data+k, n-k, 0);
            if (r <= 0 || (udp && r != n)) return 4;
            k += r;
        }
        for (int k = 0; k < n;) {
            struct pollfd p = {fd, POLLIN, 0};
            if (j % 3 == 1 && poll(&p, 1, -1) != 1) return 5;
            if (j % 3 == 2 && kevent(q, 0, 0, &event, 1, 0) != 1) return 6;
            int r = j % 2 ? read(fd, reply+k, n-k) : recv(fd, reply+k, n-k, 0);
            if (r <= 0 || (udp && r != n)) return 7;
            k += r;
        }
        if (write(out, reply, n) != n) return 8;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 1;
    for (int i = 0; i < CLIENTS; i++) {
        int pid = fork();
        if (pid < 0) return 1;
        if (!pid) {
            int r = exchange(i, atoi(argv[i < 12 ? 1 : 2]));
            if (r) printf("client %d failed at %d\n", i, r);
            exit(r);
        }
    }
    for (int i = 0; i < CLIENTS; i++) {
        int status;
        if (wait(&status) < 0 || status) return 1;
    }
    return 0;
}
