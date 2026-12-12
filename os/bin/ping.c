/* ping [-c COUNT] [-i MS] HOST - ICMP echo, through an ICMP datagram
 * socket: we send the echo request, the kernel adds the IP header, and
 * replies come back as whole IP packets (os/modules/inet4/udp.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <arpa/inet.h>
#include <netdb.h>

static long sent, got, tmin = -1, tmax, tsum;
static char *host;
static struct in_addr dst;

static long csum(char *p, int n)
{
    long s = 0;
    for (int i = 0; i + 1 < n; i += 2) s += (p[i] & 255) * 256 + (p[i + 1] & 255);
    if (n % 2) s += (p[n - 1] & 255) * 256;
    while (s > 65535) s = s % 65536 + s / 65536;
    return 65535 - s;
}

static void summary(int sig)
{
    printf("\n--- %s ping statistics ---\n", host);
    printf("%ld packets transmitted, %ld received, %ld%% packet loss\n", sent, got,
           sent ? (sent - got) * 100 / sent : 0);
    if (got) printf("rtt min/avg/max = %ld/%ld/%ld ms\n", tmin, tsum / got, tmax);
    exit(got ? 0 : 1);
}

/* the sequence of the echo request an ICMP error quotes, or -1 */
static long error_seq(char *q, long n, int id)
{
    if ((q[0] != 3 && q[0] != 11) || n < 36) return -1;
    char *ip = q + 8;
    int hl = (ip[0] & 15) * 4;
    if (hl < 20 || n < 8 + hl + 8) return -1;
    char *e = ip + hl;
    if ((e[4] & 255) * 256 + (e[5] & 255) != id) return -1;
    return (e[6] & 255) * 256 + (e[7] & 255);
}

static char *error_text(char *q)
{
    if (q[0] == 11 && q[1] == 0) return "Time to live exceeded";
    if (q[0] == 3 && q[1] == 0) return "Destination Net Unreachable";
    if (q[0] == 3 && q[1] == 3) return "Destination Port Unreachable";
    if (q[0] == 3 && q[1] == 4) return "Fragmentation needed";
    return "Destination unreachable";
}

int main(int argc, char **argv)
{
    long count = -1, interval = 1000, ttl = 64;
    int i;
    for (i = 1; i < argc - 1 && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-c")) count = atol(argv[++i]);
        else if (!strcmp(argv[i], "-i")) interval = atol(argv[++i]);
        else if (!strcmp(argv[i], "-t")) ttl = atol(argv[++i]);
        else break;
    }
    if (i != argc - 1 || ttl < 1 || ttl > 255) {
        fprintf(stderr, "usage: ping [-c COUNT] [-i MS] [-t TTL] HOST\n");
        return 2;
    }
    host = argv[i];
    struct hostent *h = gethostbyname(host);
    if (!h) { fprintf(stderr, "ping: %s: unknown host\n", host); return 2; }
    memcpy(&dst, h->h_addr, sizeof dst);
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (fd < 0) { perror("ping: socket"); return 2; }
    int ittl = (int)ttl;
    if (setsockopt(fd, IPPROTO_IP, IP_TTL, &ittl, sizeof ittl) < 0) { perror("ping: setsockopt"); return 2; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr = dst;
    signal(SIGINT, summary);
    int id = getpid() % 65536;
    printf("PING %s (%s): 56 data bytes\n", host, inet_ntoa(dst));
    for (long seq = 1; count < 0 || seq <= count; seq++) {
        char p[64], r[1500];
        memset(p, 0, sizeof p);
        p[0] = 8;
        p[4] = (char)(id / 256); p[5] = (char)(id % 256);
        p[6] = (char)(seq / 256 % 256); p[7] = (char)(seq % 256);
        for (int k = 8; k < 64; k++) p[k] = (char)k;
        long c = csum(p, 64);
        p[2] = (char)(c / 256); p[3] = (char)(c % 256);
        long t0 = uptime();
        if (sendto(fd, p, 64, 0, (struct sockaddr *)&sa, sizeof sa) < 0) { perror("ping: sendto"); return 2; }
        sent++;
        long left = interval;
        while (left > 0) {
            struct pollfd pf;
            pf.fd = fd;
            pf.events = POLLIN;
            if (poll(&pf, 1, left) <= 0) break;
            long n = recv(fd, r, sizeof r, 0);
            long now = uptime();
            left = interval - (now - t0);
            if (n < 28) continue;
            int hl = (r[0] & 15) * 4;
            if (hl < 20 || hl >= n) continue;
            char *q = r + hl;
            struct in_addr from;
            from.s_addr = htonl((in_addr_t)((((r[12] & 255) * 256L + (r[13] & 255)) * 256 + (r[14] & 255)) * 256 + (r[15] & 255)));
            if (q[0] == 3 || q[0] == 11) {
                long es = error_seq(q, n - hl, id);
                if (es >= 0) printf("From %s icmp_seq=%ld %s\n", inet_ntoa(from), es, error_text(q));
                continue;
            }
            if (q[0] != 0 || (q[4] & 255) * 256 + (q[5] & 255) != id) continue;
            long rs = (q[6] & 255) * 256 + (q[7] & 255);
            long t = now - t0;
            printf("%ld bytes from %s: icmp_seq=%ld ttl=%d time=%ld ms\n", n - hl, inet_ntoa(from), rs,
                   r[8] & 255, t);
            if (rs == seq) {
                got++;
                tsum += t;
                if (tmin < 0 || t < tmin) tmin = t;
                if (t > tmax) tmax = t;
            }
        }
        if (left > 0 && (count < 0 || seq < count)) msleep(left);
    }
    summary(0);
    return 0;
}
