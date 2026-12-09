/* fakedns - the router suite's upstream name server (built on the guest
 * with cc): every name has the address 10.0.0.53, TTL 300, except
 * nx.test, which does not exist. Each query is printed as
 * "FAKEDNS-Q NAME", so the suite counts what reached it. */
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

int main(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("fakedns"); return 1; }
    printf("FAKEDNS-UP\n");
    fflush(stdout);
    for (;;) {
        unsigned char m[512], r[600];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = (int)recvfrom(fd, m, sizeof m, 0, (struct sockaddr *)&from, &fl);
        if (n < 17 || m[2] >= 128) continue;
        char name[256];
        int at = 12, k = 0;
        while (at < n && m[at] && k < 250) {
            int c = m[at++];
            for (int i = 0; i < c && at < n; i++) name[k++] = (char)m[at++];
            name[k++] = '.';
        }
        name[k ? k - 1 : 0] = 0;
        int qend = at + 5;                     /* the zero, type, class */
        if (qend > n) continue;
        printf("FAKEDNS-Q %s\n", name);
        fflush(stdout);
        int nx = !strcmp(name, "nx.test");
        memcpy(r, m, (size_t)qend);
        r[2] = (unsigned char)(128 | (m[2] % 2));          /* a response, RD as asked */
        r[3] = (unsigned char)(128 | (nx ? 3 : 0));        /* RA; NXDOMAIN or NOERROR */
        r[4] = 0; r[5] = 1;
        r[6] = 0; r[7] = (unsigned char)(nx ? 0 : 1);
        r[8] = r[9] = r[10] = r[11] = 0;
        int len = qend;
        if (!nx) {
            unsigned char ans[16] = { 192, 12, 0, 1, 0, 1, 0, 0, 1, 44, 0, 4, 10, 0, 0, 53 };
            memcpy(r + len, ans, sizeof ans);
            len += (int)sizeof ans;
        }
        sendto(fd, r, len, 0, (struct sockaddr *)&from, sizeof from);
    }
}
