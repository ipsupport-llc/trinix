/* ifconfig [IFACE [ADDR] [netmask MASK] [up|down]] - network interfaces.
 * The device side (MAC, MTU, counters) comes from the core, the address
 * from the family (ioctls on any socket; net/if.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <arpa/inet.h>

static int fd;

static int req(char *name, long r, struct ifreq *ifr)
{
    snprintf(ifr->ifr_name, IFNAMSIZ, "%s", name);
    return ioctl(fd, r, ifr);
}

static char *ip(long a)
{
    static char b[2][16];
    static int k;
    struct in_addr x;
    x.s_addr = htonl((in_addr_t)a);       /* the ioctls' numbers are host order */
    k = 1 - k;
    inet_ntop(AF_INET, &x, b[k], 16);
    return b[k];
}

static void show(char *name)
{
    struct ifreq r;
    long addr = 0, mask = 0, flags, mtu, st[7];
    if (req(name, SIOCGIFFLAGS, &r) < 0) { perror(name); exit(1); }
    flags = r.ifr_v[0];
    req(name, SIOCGIFMTU, &r);
    mtu = r.ifr_v[0];
    if (req(name, SIOCGIFADDR, &r) == 0) addr = r.ifr_v[0];
    if (req(name, SIOCGIFNETMASK, &r) == 0) mask = r.ifr_v[0];
    printf("%s: flags=%ld<%s%s%s>  mtu %ld\n", name, flags, flags & IFF_UP ? "UP" : "DOWN",
           flags & IFF_LOOPBACK ? ",LOOPBACK" : "", flags & IFF_RUNNING ? ",RUNNING" : "", mtu);
    if (addr) printf("        inet %s  netmask %s\n", ip(addr), ip(mask));
    req(name, SIOCGIFHWADDR, &r);
    if (!(flags & IFF_LOOPBACK)) printf("        ether %02lx:%02lx:%02lx:%02lx:%02lx:%02lx\n", r.ifr_v[0], r.ifr_v[1], r.ifr_v[2],
           r.ifr_v[3], r.ifr_v[4], r.ifr_v[5]);
    req(name, SIOCGIFSTATS, &r);
    for (int i = 0; i < 7; i++) st[i] = r.ifr_v[i];
    printf("        RX packets %ld  bytes %ld  dropped %ld\n", st[0], st[1], st[2]);
    printf("        TX packets %ld  bytes %ld  dropped %ld  errors %ld\n", st[3], st[4], st[6], st[5]);
}

int main(int argc, char **argv)
{
    struct ifreq r;
    struct in_addr a;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("ifconfig: socket (is inet4 loaded?)"); return 1; }
    if (argc == 2 && !strcmp(argv[1], "-a")) argc = 1;   /* all: what it shows anyway */
    if (argc < 2) {
        for (long i = 1; i <= 4; i++) {
            r.ifr_v[0] = i;
            if (ioctl(fd, SIOCGIFNAME, &r) == 0) { char n[16]; strcpy(n, r.ifr_name); show(n); }
        }
        return 0;
    }
    char *name = argv[1];
    if (argc == 2) { show(name); return 0; }
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "up") || !strcmp(argv[i], "down")) {
            req(name, SIOCGIFFLAGS, &r);
            r.ifr_v[0] = argv[i][0] == 'u' ? r.ifr_v[0] | IFF_UP : r.ifr_v[0] - (r.ifr_v[0] & IFF_UP);
            if (req(name, SIOCSIFFLAGS, &r) < 0) { perror(name); return 1; }
        } else if (!strcmp(argv[i], "netmask") && i + 1 < argc) {
            if (!inet_aton(argv[++i], &a)) { fprintf(stderr, "ifconfig: bad mask %s\n", argv[i]); return 1; }
            r.ifr_v[0] = (long)ntohl(a.s_addr);
            if (req(name, SIOCSIFNETMASK, &r) < 0) { perror(name); return 1; }
        } else if (inet_aton(argv[i], &a)) {
            r.ifr_v[0] = (long)ntohl(a.s_addr);
            if (req(name, SIOCSIFADDR, &r) < 0) { perror(name); return 1; }
        } else {
            fprintf(stderr, "usage: ifconfig [IFACE [ADDR] [netmask MASK] [up|down]]\n");
            return 2;
        }
    }
    return 0;
}
