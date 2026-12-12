/* One bounded process keeps 50 HTTP sessions open and checks their framing. */
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define CLIENTS 50

static char *get = "GET /s.txt HTTP/1.1\r\nHost: localhost\r\n\r\n";

static void require(int ok, char *what)
{
    if (!ok) {
        fprintf(stderr, "evclients: %s\n", what);
        exit(1);
    }
}

static int dial(int port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    require(s >= 0 && connect(s, (struct sockaddr *)&sa, sizeof sa) == 0, "connect");
    return s;
}

static void send_text(int s, char *text)
{
    long left = strlen(text);
    while (left) {
        long n = write(s, text, left);
        require(n > 0, "write");
        text += n;
        left -= n;
    }
}

static void read_exact(int s, char *b, long left)
{
    while (left) {
        long n = read(s, b, left);
        require(n > 0, "short response");
        b += n;
        left -= n;
    }
}

static void line(int s, char *b, long cap)
{
    for (long i = 0; i < cap - 1; i++) {
        read_exact(s, b + i, 1);
        if (b[i] == '\n') { b[i + 1] = 0; return; }
    }
    require(0, "long header");
}

static void response(int s, char *status, char *expected)
{
    char b[512], body[512];
    line(s, b, sizeof b);
    require(!strcmp(b, status), b);
    long length = -1, used = 0;
    int chunked = 0;
    for (;;) {
        line(s, b, sizeof b);
        if (!strcmp(b, "\r\n")) break;
        if (!strncasecmp(b, "Content-Length:", 15)) length = atol(b + 15);
        if (!strcasecmp(b, "Transfer-Encoding: chunked\r\n")) chunked = 1;
    }
    if (chunked) {
        require(length < 0, "ambiguous framing");
        for (;;) {
            line(s, b, sizeof b);
            long n = strtol(b, 0, 16);
            require(n >= 0 && n < (long)sizeof body - used, "long chunk");
            read_exact(s, body + used, n);
            used += n;
            line(s, b, sizeof b);
            require(!strcmp(b, "\r\n"), "chunk terminator");
            if (!n) break;
        }
    } else {
        require(length >= 0 && length < (long)sizeof body, "content length");
        read_exact(s, body, length);
        used = length;
    }
    body[used] = 0;
    require(!strcmp(body, expected), body);
}

static void closed(int s)
{
    struct pollfd p;
    p.fd = s;
    p.events = POLLIN;
    require(poll(&p, 1, 20000) > 0, "peer did not close");
    char b;
    long n = read(s, &b, 1);
    require(n == 0 || (n < 0 && errno == ECONNRESET), "expected close");
    close(s);
}

int main(void)
{
    alarm(120);
    signal(SIGPIPE, SIG_IGN);
    int half = dial(8095);
    send_text(half, "GET /s.txt HTTP/1.1\r\nHost: local");
    int fd[CLIENTS];
    for (int i = 0; i < CLIENTS; i++) fd[i] = dial(8095);
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < CLIENTS; i++) send_text(fd[i], get);
        for (int i = 0; i < CLIENTS; i++) response(fd[i], "HTTP/1.1 200 OK\r\n", "static-ok\n");
        if (!round) closed(dial(8095));
    }
    /* The last pair is beyond the wide window pool. Exercise growth
     * of both ordinary rings and reuse after the reply drains. */
    char padding[2049];
    memset(padding, 'x', sizeof padding - 1);
    padding[sizeof padding - 1] = 0;
    int last = fd[CLIENTS - 1];
    send_text(last, "GET /big.txt HTTP/1.1\r\nHost: localhost\r\nX-Pad: ");
    send_text(last, padding);
    send_text(last, "\r\n\r\n");
    char header[512];
    line(last, header, sizeof header);
    require(!strcmp(header, "HTTP/1.1 200 OK\r\n"), "big status");
    do { line(last, header, sizeof header); } while (strcmp(header, "\r\n"));
    for (int i = 1; i <= 20000; ) {
        long n = 0;
        while (i <= 20000 && n < 2000)
            n += snprintf(padding + n, sizeof padding - n, "%d\n", i++);
        char data[2049];
        read_exact(last, data, n);
        require(!memcmp(data, padding, n), "big contents");
    }
    send_text(last, get);
    response(last, "HTTP/1.1 200 OK\r\n", "static-ok\n");
    send_text(half, "host\r\nConnection: close\r\n\r\n");
    response(half, "HTTP/1.1 200 OK\r\n", "static-ok\n");
    closed(half);
    send_text(fd[0], "POST /app/form HTTP/1.1\r\nHost: localhost\r\nContent-Length: 3\r\n\r\nabc"
                     "GET /s.txt HTTP/1.1\r\nHost: localhost\r\n\r\n");
    response(fd[0], "HTTP/1.1 200 OK\r\n", "body=abc\n");
    response(fd[0], "HTTP/1.1 200 OK\r\n", "static-ok\n");
    for (int i = 0; i < CLIENTS; i++) close(fd[i]);

    int idle = dial(8096);
    send_text(idle, get);
    response(idle, "HTTP/1.1 200 OK\r\n", "static-ok\n");
    closed(idle);

    int slow = dial(8081);
    send_text(slow, "GET /app/slow HTTP/1.0\r\n\r\n");
    int fast = dial(8081);
    send_text(fast, get);
    response(fast, "HTTP/1.1 200 OK\r\n", "static-ok\n");
    close(fast);
    response(slow, "HTTP/1.0 504 Gateway Timeout\r\n", "504 Gateway Timeout\n");
    closed(slow);
    puts("EVCLIENTS-OK");
    return 0;
}
