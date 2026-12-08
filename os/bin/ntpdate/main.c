/* Query one or more IPv4 servers and optionally step CLOCK_REALTIME. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "sntp.h"

#define REPLY_MS 2000
#define MAX_SERVERS 3
#define STEP_MS 100                 /* below this, leave the clock alone */

static int usage(void)
{
    fprintf(stderr, "usage: ntpdate [-q] [-p port] server ... (up to three)\n");
    return 2;
}

static int exchange(int fd, long long *offset, long long *corrected)
{
    unsigned char request[SNTP_PACKET], reply[SNTP_PACKET], nonce[2];
    int random = open("/dev/urandom", O_RDONLY);
    if (random < 0) return -1;
    long got = read(random, nonce, sizeof nonce);
    close(random);
    if (got != sizeof nonce) { errno = EIO; return -1; }

    struct timespec rt;
    long start = uptime();
    if (clock_gettime(CLOCK_REALTIME, &rt) < 0) return -1;
    /* Leave headroom for era unfolding and differences in milliseconds. */
    if (rt.tv_sec < -(LLONG_MAX / 2000) || rt.tv_sec > LLONG_MAX / 2000) {
        errno = EOVERFLOW;
        return -1;
    }
    long long t1 = (long long)rt.tv_sec * 1000 + rt.tv_nsec / 1000000;
    sntp_request(request, t1, nonce);
    if (send(fd, request, sizeof request, 0) != sizeof request) return -1;

    struct pollfd p;
    p.fd = fd;
    p.events = POLLIN;
    long left;
    while ((left = REPLY_MS - (uptime() - start)) > 0) {
        int ready = poll(&p, 1, (int)left);
        if (!ready) break;
        if (ready < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        long len = recv(fd, reply, sizeof reply, 0);
        long long t4 = t1 + (uptime() - start);
        if (len >= 0 && !sntp_offset(reply, len, request, t1, t4, offset)) {
            *corrected = t4 + *offset;
            return 0;
        }
        if (len < 0 && errno != EINTR && errno != EAGAIN) return -1;
    }
    errno = ETIMEDOUT;
    return -1;
}

static int query(char *server, char *port, long long *offset, long long *corrected)
{
    struct addrinfo hints = { 0 }, *ai;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    int error = getaddrinfo(server, port, &hints, &ai);
    if (error) {
        fprintf(stderr, "ntpdate: %s: %s\n", server, gai_strerror(error));
        return -1;
    }
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int result = -1;
    if (fd >= 0 && connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
        result = exchange(fd, offset, corrected);
    int saved = errno;
    if (fd >= 0) close(fd);
    freeaddrinfo(ai);
    if (result < 0) {
        errno = saved;
        fprintf(stderr, "ntpdate: %s: ", server);
        perror(saved == ETIMEDOUT ? "no usable reply" : "query");
    }
    return result;
}

int main(int argc, char **argv)
{
    int opt, query_only = 0;
    char *port = "123";
    while ((opt = getopt(argc, argv, "qp:")) != -1) {
        if (opt == 'q') query_only = 1;
        else if (opt == 'p') {
            char *end;
            long value = strtol(optarg, &end, 10);
            if (*end || value < 1 || value > 65535) return usage();
            port = optarg;
        } else return usage();
    }
    if (argc - optind < 1 || argc - optind > MAX_SERVERS) return usage();
    if (!query_only && geteuid() != 0) {
        errno = EPERM;
        perror("ntpdate: setting the clock");
        return 1;
    }

    for (int i = optind; i < argc; i++) {
        long long offset, corrected;
        if (query(argv[i], port, &offset, &corrected) < 0) continue;
        int step = !query_only && (offset <= -STEP_MS || offset >= STEP_MS);
        if (step) {
            struct timespec ts;
            long long seconds = corrected / 1000;
            ts.tv_nsec = (long)(corrected % 1000) * 1000000;
            if (ts.tv_nsec < 0) { seconds--; ts.tv_nsec += 1000000000; }
            if (seconds < LONG_MIN || seconds > LONG_MAX) {
                errno = EOVERFLOW;
                perror("ntpdate: corrected time");
                return 1;
            }
            ts.tv_sec = (long)seconds;
            if (clock_settime(CLOCK_REALTIME, &ts) < 0) {
                perror("ntpdate: clock_settime");
                return 1;
            }
        }
        long long magnitude = offset < 0 ? -offset : offset;
        printf("%s: offset %s%lld.%03ld s%s\n", argv[i], offset < 0 ? "-" : "+",
               magnitude / 1000, (long)(magnitude % 1000),
               step ? " (clock stepped)" : "");
        return 0;
    }
    return 1;
}
