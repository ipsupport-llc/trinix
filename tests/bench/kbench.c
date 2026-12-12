/* kbench.c - the kernel's basic costs, the same program on Debian and trinix:
 * getppid, a pipe round trip between two processes, fork+exec+wait. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <time.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv)
{
    long n = 1000000;
    double t0 = now();
    for (long i = 0; i < n; i++) getppid();
    double t = now() - t0;
    printf("getppid      %8.3f us\n", t / n * 1e6);

    int a[2], b[2];
    if (pipe(a) || pipe(b)) return 1;
    long r = 100000;
    char c = 'x';
    if (fork() == 0) {
        for (long i = 0; i < r; i++) { if (read(a[0], &c, 1) != 1) _exit(1); write(b[1], &c, 1); }
        _exit(0);
    }
    t0 = now();
    for (long i = 0; i < r; i++) { write(a[1], &c, 1); if (read(b[0], &c, 1) != 1) return 1; }
    t = now() - t0;
    wait(0);
    printf("pipe rtt     %8.3f us\n", t / r * 1e6);

    long f = argc > 1 ? atol(argv[1]) : 1000;
    t0 = now();
    for (long i = 0; i < f; i++) {
        pid_t p = fork();
        if (p == 0) { execl("/bin/true", "true", (char *)0); _exit(127); }
        int st; waitpid(p, &st, 0);
    }
    t = now() - t0;
    printf("fork+exec    %8.3f us\n", t / f * 1e6);
    return 0;
}
