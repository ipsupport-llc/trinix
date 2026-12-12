/* cc -O2 tests/httpd/load.c -o /tmp/load
 * echo static-ok > s.txt in the document root. Run load IPv4 PORT C R.
 * Open all C before timing R rounds of send-all, receive-all. */
#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static long millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int send_get(int fd, char *request)
{
    long left = strlen(request);
    while (left) {
        long n = write(fd, request, left);
        if (n <= 0) return -1;
        request += n;
        left -= n;
    }
    return 0;
}

static int receive(int fd)
{
    char buf[1024];
    long used = 0;
    while (used < (long)sizeof buf - 1) {
        long n = read(fd, buf + used, sizeof buf - 1 - used);
        if (n <= 0) break;
        used += n;
        buf[used] = 0;
        char *end = strstr(buf, "\r\n\r\n");
        if (end && buf + used - end >= 14)
            return !strncmp(buf, "HTTP/1.1 200 OK\r\n", 17) &&
                   strstr(buf, "\r\nContent-Length: 10\r\n") &&
                   buf + used - end == 14 && !memcmp(end + 4, "static-ok\n", 10);
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    if (argc != 5 || inet_pton(AF_INET, argv[1], &sa.sin_addr) != 1 ||
        atoi(argv[2]) < 1 || atoi(argv[2]) > 65535 ||
        atoi(argv[3]) < 1 || atoi(argv[3]) > 65536 ||
        atoi(argv[4]) < 1 || atoi(argv[4]) > 1000000) {
        fprintf(stderr, "usage: load IPv4 PORT CONNECTIONS ROUNDS\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    alarm(480);
    int count = atoi(argv[3]), rounds = atoi(argv[4]);
    struct rlimit lim;
    if (!getrlimit(RLIMIT_NOFILE, &lim) && lim.rlim_cur < (rlim_t)count + 4) {
        lim.rlim_cur = count + 4;
        if (setrlimit(RLIMIT_NOFILE, &lim)) { perror("setrlimit"); return 1; }
    }
    sa.sin_family = AF_INET;
    sa.sin_port = htons(atoi(argv[2]));
    char request[128];
    snprintf(request, sizeof request, "GET /s.txt HTTP/1.1\r\nHost: %s\r\n\r\n", argv[1]);
    int *fd = calloc(count, sizeof *fd);
    if (!fd) return 1;
    int opened = 0;
    for (; opened < count; opened++) {
        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0 || connect(s, (struct sockaddr *)&sa, sizeof sa)) {
            perror("load: connect");
            if (s >= 0) close(s);
            break;
        }
        fd[opened] = s;
    }
    long start = millis(), ok = 0;
    for (int r = 0; r < rounds; r++) {
        for (int i = 0; i < opened; i++)
            if (fd[i] >= 0 && send_get(fd[i], request)) {
                close(fd[i]);
                fd[i] = -1;
            }
        for (int i = 0; i < opened; i++) {
            if (fd[i] < 0) continue;
            if (receive(fd[i])) ok++;
            else { close(fd[i]); fd[i] = -1; }
        }
    }
    long ms = millis() - start;
    long failed = (long)count * rounds - ok;
    printf("connections=%d requests=%ld ms=%ld requests/s=%ld failures=%ld\n",
           opened, ok, ms, ok * 1000 / (ms ? ms : 1), failed);
    for (int i = 0; i < opened; i++) if (fd[i] >= 0) close(fd[i]);
    free(fd);
    return failed != 0;
}
