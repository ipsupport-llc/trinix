/* Offline pty fixture: the same scripted replies as server.py, served inside
 * the guest when the host sandbox prohibits listening sockets. Every wait
 * and transfer is bounded. This is a test program, not an installed command. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>

static int ready(int fd)
{
    struct pollfd p;
    p.fd = fd; p.events = POLLIN; p.revents = 0;
    return poll(&p, 1, 30000) > 0;
}

int main(int argc, char **argv)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), yes = 1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(8080);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 4) < 0) return 1;
    puts("fixture ready"); fflush(stdout);
    for (int round = argc > 1 ? 1 : 0; round < 6; round++) {
        if (!ready(s)) return 2;
        int c = accept(s, 0, 0);
        if (c < 0) return 3;
        char req[65536];
        long n = 0, wanted = sizeof req - 1;
        for (int part = 0; part < 1000 && n < wanted; part++) {
            if (!ready(c)) return 4;
            long k = recv(c, req + n, sizeof req - n - 1, 0);
            if (k <= 0) return 5;
            n += k; req[n] = 0;
            char *end = strstr(req, "\r\n\r\n"), *length = strstr(req, "Content-Length:");
            if (end && length) wanted = end - req + 4 + atol(length + 15);
            if (wanted >= (long)sizeof req) return 6;
        }
        if (n != wanted) return 7;
        if (!round) {
            puts("fixture cancel waiting"); fflush(stdout);
            if (!ready(c) || recv(c, req, 1, 0) != 0) return 8;
        } else {
            char path[80], data[8192];
            snprintf(path, sizeof path, "/tmp/reply%d", round - 1);
            FILE *f = fopen(path, "r");
            if (!f) return 9;
            long count = fread(data, 1, sizeof data, f);
            fclose(f);
            for (int part = 0; part < 1000 && count > 0; part++) {
                long k = send(c, data, count, 0);
                if (k <= 0) return 10;
                count -= k; memmove(data, data + k, count);
            }
            if (count) return 11;
        }
        close(c);
    }
    close(s);
    puts("fixture done");
    return 0;
}
