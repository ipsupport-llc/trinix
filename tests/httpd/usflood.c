/* tests/httpd/usflood.c - pushes 100 KB of patterned bytes through an
 * AF_UNIX socketpair and verifies every one arrives, to prove (or
 * disprove) the guest unix stream path the httpd suite relies on.
 * Prints "USFLOOD-OK n" or "USFLOOD-BAD ...". */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

#define N 100000

static void fill(char *b, long off, long k)
{
    for (long i = 0; i < k; i++) b[i] = 'a' + (char)((off + i) % 26);
}

/* bind+listen+accept path (the testapp/httpd shape), record-shaped
 * writes on one side, exact-size reads on the other */
static int accept_path(void)
{
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    un.sun_family = AF_UNIX;
    strcpy(un.sun_path, "/tmp/uflood.sock");
    unlink(un.sun_path);
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0 || bind(srv, (struct sockaddr *)&un, sizeof un) < 0 ||
        listen(srv, 4) < 0) { perror("srv"); return 1; }
    pid_t p = fork();
    if (p == 0) {
        /* the "app": connect, then write 8B hdr + 65535 + hdr + rest */
        close(srv);
        int c = socket(AF_UNIX, SOCK_STREAM, 0);
        while (connect(c, (struct sockaddr *)&un, sizeof un) < 0) usleep(20000);
        char b[65536];
        fill(b, 0, N < 65536 ? N : 65536);
        char h[8] = {1, 6, 0, 1, (char)(N >> 8), (char)N, 0, 0};
        if (write(c, h, 8) != 8) { _exit(2); }
        for (long off = 0; off < N; ) {
            long k = N - off < 65536 ? N - off : 65536;
            fill(b, off, k);
            long w = write(c, b, k);
            if (w <= 0) _exit(3);
            off += w;
        }
        _exit(0);
    }
    int c = accept(srv, 0, 0);
    if (c < 0) { perror("accept"); return 1; }
    /* the "httpd": reads the 8B header then exactly N bytes */
    char h[8], b[8192];
    long need = 8, got = 0;
    while (need > 0) { long k = read(c, h + 8 - need, need); if (k <= 0) break; need -= k; }
    for (;;) {
        long k = read(c, b, sizeof b);
        if (k <= 0) break;
        for (long i = 0; i < k; i++)
            if (b[i] != 'a' + (char)((got + i) % 26)) {
                printf("USFLOOD2-BAD at %ld: got %c want %c\n",
                       got + i, b[i], 'a' + (char)((got + i) % 26));
                return 1;
            }
        got += k;
    }
    if (got == N) { printf("USFLOOD2-OK %ld\n", got); return 0; }
    printf("USFLOOD2-BAD short: %ld of %d\n", got, N);
    return 1;
}

int main(void)
{
    int sp[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sp) < 0) { perror("socketpair"); return 1; }
    pid_t p = fork();
    if (p < 0) { perror("fork"); return 1; }
    if (p == 0) {
        close(sp[0]);
        char b[4096];
        for (long off = 0; off < N; ) {
            long k = N - off < (long)sizeof b ? N - off : (long)sizeof b;
            for (long i = 0; i < k; i++) b[i] = 'a' + (char)((off + i) % 26);
            long w = write(sp[1], b, k);
            if (w <= 0) { fprintf(stderr, "write %ld: %ld\n", off, w); _exit(1); }
            off += w;
        }
        _exit(0);
    }
    close(sp[1]);
    char b[8192];
    long got = 0;
    int bad = 0;
    for (;;) {
        long k = read(sp[0], b, sizeof b);
        if (k < 0) { perror("read"); break; }
        if (k == 0) break;
        for (long i = 0; i < k; i++)
            if (b[i] != 'a' + (char)((got + i) % 26)) {
                printf("USFLOOD-BAD at %ld: got %c want %c\n",
                       got + i, b[i], 'a' + (char)((got + i) % 26));
                bad = 1;
                break;
            }
        got += k;
        if (bad) break;
    }
    int st;
    waitpid(p, &st, 0);
    if (!bad && got == N) printf("USFLOOD-OK %ld\n", got);
    else if (!bad) printf("USFLOOD-BAD short: %ld of %d\n", got, N);
    int r = bad || got != N;
    return r | accept_path();
}
