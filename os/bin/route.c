/* route - the IPv4 route table of inet4 (os/modules/inet4.c, route(8)):
 * the connected subnets of the interfaces and up to 16 static routes.
 *
 *   route [show]                         the table
 *   route add default GW [dev IF]
 *   route add -net NET/LEN GW [dev IF]   also NET -netmask MASK, or NET/LEN alone
 *   route add -host ADDR GW [dev IF]
 *   route del|delete default | -net NET/LEN | -host ADDR
 *
 * The forms are FreeBSD's, so /etc/rc.conf's route_NAME lines read the
 * same (static_routes, /etc/defaults/rc.net). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <arpa/inet.h>

static int fd;

static char *ip(long v, char *b)
{
    struct in_addr a;
    a.s_addr = htonl((in_addr_t)v);       /* the routing ioctls' numbers are host order */
    inet_ntop(AF_INET, &a, b, 16);
    return b;
}

static long mask_for(long prefix) { return prefix ? 4294967296L - (1L << (32 - prefix)) : 0; }

static int addr(const char *s, long *v)
{
    struct in_addr a;
    if (!inet_aton(s, &a)) return 0;
    *v = (long)ntohl(a.s_addr);
    return 1;
}

/* ADDR/LEN: an address and a prefix length of 0..32 */
static int prefix(const char *s, long *net, long *mask)
{
    char b[32];
    const char *slash = strchr(s, '/');
    long len = 0;
    if (!slash || slash == s || !slash[1] || slash - s >= (long)sizeof b) return 0;
    memcpy(b, s, slash - s);
    b[slash - s] = 0;
    for (const char *p = slash + 1; *p; p++) {
        if (*p < '0' || *p > '9' || (len = len * 10 + *p - '0') > 32) return 0;
    }
    if (!addr(b, net)) return 0;
    *mask = mask_for(len);
    return 1;
}

static int usage(void)
{
    fprintf(stderr, "usage: route [show]\n"
                    "       route add default GW [dev IF]\n"
                    "       route add -net NET/LEN GW [dev IF]   (or NET -netmask MASK GW)\n"
                    "       route add -host ADDR GW [dev IF]\n"
                    "       route del default | -net NET/LEN | -net NET -netmask MASK | -host ADDR\n");
    return 2;
}

static int show(void)
{
    struct ifreq r;
    char d[16], g[16], m[16], flags[8];
    printf("%-15s %-15s %-15s %-6s %s\n", "Destination", "Gateway", "Netmask", "Iface", "Flags");
    for (long i = 0;; i++) {
        memset(&r, 0, sizeof r);
        r.ifr_v[0] = i;
        if (ioctl(fd, SIOCGRTAB, &r) < 0) {
            if (!i) { perror("route"); return 1; }
            return 0;
        }
        if (r.ifr_v[1] == 0 && r.ifr_v[0] == 0) strcpy(d, "default");
        else ip(r.ifr_v[0], d);
        if (r.ifr_v[2]) ip(r.ifr_v[2], g);
        else strcpy(g, "-");
        ip(r.ifr_v[1], m);
        flags[0] = 'U';
        flags[1] = 0;
        if (r.ifr_v[4] & RTF_CONNECTED) strcat(flags, "C");
        if (r.ifr_v[4] & RTF_STATIC) strcat(flags, "S");
        if (r.ifr_v[2]) strcat(flags, "G");
        if (r.ifr_v[1] == -1 || r.ifr_v[1] == 4294967295L) strcat(flags, "H");
        printf("%-15s %-15s %-15s %-6s %s\n", d, g, m, r.ifr_name[0] ? r.ifr_name : "-", flags);
    }
}

int main(int argc, char **argv)
{
    struct ifreq r;
    long dest = 0, mask = 0, gw = 0;
    int i = 2, add;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("route: socket (is inet4 loaded?)"); return 1; }
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "show"))) return show();
    if (argc < 3) return usage();
    if (!strcmp(argv[1], "add")) add = 1;
    else if (!strcmp(argv[1], "del") || !strcmp(argv[1], "delete")) add = 0;
    else return usage();
    memset(&r, 0, sizeof r);
    if (!strcmp(argv[i], "default")) i++;
    else if (!strcmp(argv[i], "-host")) {
        if (i + 1 >= argc || !addr(argv[i + 1], &dest)) return usage();
        mask = 4294967295L;
        i += 2;
    } else {
        if (!strcmp(argv[i], "-net")) i++;
        if (i >= argc) return usage();
        if (i + 2 < argc && !strcmp(argv[i + 1], "-netmask")) {
            if (!addr(argv[i], &dest) || !addr(argv[i + 2], &mask)) return usage();
            i += 3;
        } else {
            if (!prefix(argv[i], &dest, &mask)) return usage();
            i++;
        }
    }
    if (add) {
        if (i >= argc || !addr(argv[i], &gw)) return usage();
        i++;
        if (i + 1 < argc && !strcmp(argv[i], "dev") && strlen(argv[i + 1]) < IFNAMSIZ) {
            strcpy(r.ifr_name, argv[i + 1]);
            i += 2;
        }
    }
    if (i != argc) return usage();
    r.ifr_v[0] = dest;
    r.ifr_v[1] = mask;
    r.ifr_v[2] = gw;
    if (ioctl(fd, add ? SIOCADDRT : SIOCDELRT, &r) < 0) {
        perror(add ? "route add" : "route delete");
        return 1;
    }
    return 0;
}
