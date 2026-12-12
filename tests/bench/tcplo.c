/* tcplo.c - TCP over loopback: one process writes, its child reads,
 * the same program on Debian and trinix. tcplo [MB [CHUNK]]: MB
 * megabytes (default 256) in CHUNK-byte writes (default 131072, as
 * iperf3). Prints Mbit/s. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv)
{
    long mb = argc > 1 ? atol(argv[1]) : 256, chunk = argc > 2 ? atol(argv[2]) : 131072;
    long total = mb * 1048576;
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(0x7f000001);
    a.sin_port = htons(5299);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1)) { perror("bind/listen"); return 1; }
    char *buf = malloc(chunk);
    memset(buf, 'x', chunk);
    pid_t p = fork();
    if (p == 0) {
        int s = accept(ls, 0, 0);
        long got = 0, r;
        while ((r = read(s, buf, chunk)) > 0) got += r;
        _exit(got == total ? 0 : 1);
    }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(s, (struct sockaddr *)&a, sizeof a)) { perror("connect"); return 1; }
    double t0 = now();
    for (long sent = 0; sent < total;) {
        long k = total - sent < chunk ? total - sent : chunk, w = write(s, buf, k);
        if (w <= 0) { perror("write"); return 1; }
        sent += w;
    }
    close(s);
    int st;
    waitpid(p, &st, 0);
    double t = now() - t0;
    printf("tcp lo %ld MB in %ld-byte writes: %.1f Mbit/s%s\n", mb, chunk, total * 8 / t / 1e6,
           WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "" : " (reader saw a different count)");
    return 0;
}
