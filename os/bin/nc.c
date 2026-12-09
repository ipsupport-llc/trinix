/* nc [-u] [-T] [-w SEC] HOST PORT, nc -l [-u] [-T] [-p] PORT - netcat:
 * stdin to the socket, the socket to stdout. With -l it waits for one
 * client (TCP) or one datagram's sender (UDP). End of stdin shuts the
 * write side; the program ends when the peer is done too.
 * -T sends trytes in the byte view (<tbytes.h>) and decodes what comes
 * in, so any tryte file gets across; both ends need it. Over UDP each
 * datagram carries at most 368 trytes (1472 bytes encoded, one
 * Ethernet frame) and is decoded on its own. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <tbytes.h>

static int usage(void)
{
    fprintf(stderr, "usage: nc [-u] [-T] [-w SEC] HOST PORT\n       nc -l [-u] [-T] [-p] PORT\n");
    return 2;
}

static int writeall(int fd, char *b, long n)
{
    while (n > 0) {
        long k = write(fd, b, n);
        if (k <= 0) return -1;
        b += k;
        n -= k;
    }
    return 0;
}

int main(int argc, char **argv)
{
    int listen_ = 0, udp = 0, tri = 0, i;
    long wait = -1;
    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        for (char *o = argv[i] + 1; *o; o++) {
            if (*o == 'l') listen_ = 1;
            else if (*o == 'u') udp = 1;
            else if (*o == 'T') tri = 1;
            else if (*o == 'p') ;
            else if (*o == 'w' && i + 1 < argc) { wait = atol(argv[++i]) * 1000; break; }
            else if (*o == 'n' || *o == 'v' || *o == 'q') ;
            else return usage();
        }
    }
    struct sockaddr_in sa, peer;
    socklen_t plen = sizeof peer;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    int s = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (s < 0) { perror("nc: socket"); return 1; }
    int connected = 0;
    if (listen_) {
        if (i != argc - 1) return usage();
        sa.sin_port = htons((in_port_t)atoi(argv[i]));
        if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) { perror("nc: bind"); return 1; }
        if (!udp) {
            if (listen(s, 1) < 0) { perror("nc: listen"); return 1; }
            int c = accept(s, (struct sockaddr *)&peer, &plen);
            if (c < 0) { perror("nc: accept"); return 1; }
            close(s);
            s = c;
            connected = 1;
        }
    } else {
        if (i != argc - 2) return usage();
        struct hostent *h = gethostbyname(argv[i]);
        if (!h) { fprintf(stderr, "nc: %s: unknown host\n", argv[i]); return 1; }
        memcpy(&sa.sin_addr, h->h_addr, sizeof sa.sin_addr);
        sa.sin_port = htons((in_port_t)atoi(argv[i + 1]));
        if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
            fprintf(stderr, "nc: connect to %s port %d: %s\n", argv[i], (int)ntohs(sa.sin_port), strerror(errno));
            return 1;
        }
        connected = 1;
    }
    char buf[2048];
    unsigned char enc[4 * 2048];
    struct tbstate ts;
    memset(&ts, 0, sizeof ts);
    int in_open = 1, net_open = 1;
    for (;;) {
        struct pollfd pf[2];
        int n = 0;
        pf[n].fd = net_open ? s : -1; pf[n].events = POLLIN; n++;
        if (in_open && connected) { pf[n].fd = 0; pf[n].events = POLLIN; n++; }
        int r = poll(pf, n, wait);
        if (r == 0) break;                         /* -w: quiet for that long */
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (net_open && pf[0].revents) {
            long k;
            if (udp && !connected) {
                k = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&peer, &plen);
                if (k >= 0 && connect(s, (struct sockaddr *)&peer, sizeof peer) == 0) connected = 1;
            } else k = read(s, buf, sizeof buf);
            if (k < 0) { if (errno != EAGAIN) { perror("nc: read"); break; } }
            else if (k == 0) {                     /* the peer is done sending */
                net_open = 0;
                if (!in_open || udp || isatty(0)) break;   /* a pipe still goes out to the end */
            } else if (tri) {                      /* bytes in, trytes out */
                if (tb_write(stdout, (unsigned char *)buf, k, &ts) < 0 || fflush(stdout)) break;
            } else if (writeall(1, buf, k) < 0) break;
        }
        if (n > 1 && pf[1].revents) {
            long k = read(0, buf, tri && udp ? 368 : sizeof buf);   /* -uT: one frame */
            if (k <= 0) {
                in_open = 0;
                if (udp && (listen_ || wait >= 0)) continue;   /* UDP has no end: -w or ^C ends it */
                if (udp || !net_open) break;
                shutdown(s, SHUT_WR);
            } else if (tri) {                      /* trytes in, bytes out */
                long m = 0;
                for (long j = 0; j < k; j++) m += tb_encode(buf[j], enc + m);
                if (writeall(s, (char *)enc, m) < 0) { perror("nc: write"); break; }
            } else if (udp ? send(s, buf, k, 0) < 0 : writeall(s, buf, k) < 0) {
                perror("nc: write");
                break;
            }
        }
    }
    if (tri) { tb_flush(stdout, &ts); fflush(stdout); }
    close(s);
    return 0;
}
