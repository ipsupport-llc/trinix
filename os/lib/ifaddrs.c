/* ifaddrs.c - interface names, indexes and addresses, in libc.
 * The kernel's interface ioctls are on any socket (os/kernel/net.c);
 * there is no ifconf, so getifaddrs walks the small ifindex space. */
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

long _socketcall(long n, long *args);

static int isocket(void)
{
    long a[6] = { AF_INET, SOCK_DGRAM, 0, 0, 0, 0 };
    return (int)_socketcall(1, a);
}

/* one interface ioctl by name: r is cleared and named first */
static int ifioctl(int fd, long req, const char *name, struct ifreq *r)
{
    memset(r, 0, sizeof *r);
    strcpy(r->ifr_name, name);
    return ioctl(fd, req, r);
}

unsigned int if_nametoindex(const char *name)
{
    struct ifreq r;
    int fd;
    if (!name || strlen(name) >= IFNAMSIZ || (fd = isocket()) < 0) return 0;
    int ok = ifioctl(fd, SIOCGIFINDEX, name, &r) == 0 ? (int)r.ifr_ifindex : 0;
    close(fd);
    return ok;
}

char *if_indextoname(unsigned int index, char *name)
{
    struct ifreq r;
    int fd;
    if (!index || !name || (fd = isocket()) < 0) return 0;
    memset(&r, 0, sizeof r);
    r.ifr_ifindex = index;
    int ok = ioctl(fd, SIOCGIFNAME, &r);
    if (ok == 0) strcpy(name, r.ifr_name);
    close(fd);
    return ok == 0 ? name : 0;
}

/* one allocation: the ifaddrs, the two socket addresses and its name.
 * The addresses come first: on trivm a struct with a long is word-aligned,
 * which a byte count after the name would not give. */
static struct ifaddrs *oneif(char *name, long flags, long addr, long mask)
{
    struct ifaddrs *ifa;
    struct sockaddr_in *sin;
    char *p;
    long need = sizeof *ifa + 2 * sizeof(struct sockaddr_in) + strlen(name) + 1;
    if (!(ifa = calloc(1, need))) return 0;
    sin = (struct sockaddr_in *)(ifa + 1);
    p = (char *)(sin + 2);
    ifa->ifa_name = p;
    strcpy(p, name);
    ifa->ifa_flags = (unsigned int)flags;
    if (addr >= 0) {
        sin->sin_family = AF_INET;
        sin->sin_addr.s_addr = htonl((in_addr_t)addr);     /* the ioctl's host-order number */
        ifa->ifa_addr = (struct sockaddr *)sin;
    }
    if (mask >= 0) {
        sin++;
        sin->sin_family = AF_INET;
        sin->sin_addr.s_addr = htonl((in_addr_t)mask);
        ifa->ifa_netmask = (struct sockaddr *)sin;
    }
    return ifa;
}

int getifaddrs(struct ifaddrs **out)
{
    struct ifaddrs *head = 0, **tail = &head;
    struct ifreq r;
    int fd, err = 0;
    if (!out) { errno = EINVAL; return -1; }
    *out = 0;
    if ((fd = isocket()) < 0) return -1;
    for (long i = 1; i <= 64; i++) {             /* NNETDEV is small; holes cost an ioctl */
        char name[IFNAMSIZ];
        long flags = 0, addr = -1, mask = -1;
        memset(&r, 0, sizeof r);
        r.ifr_ifindex = i;
        if (ioctl(fd, SIOCGIFNAME, &r) < 0) {
            if (errno == ENODEV) continue;
            err = errno;
            break;
        }
        strcpy(name, r.ifr_name);
        if (ifioctl(fd, SIOCGIFFLAGS, name, &r) == 0) flags = r.ifr_flags;
        if (ifioctl(fd, SIOCGIFADDR, name, &r) == 0) addr = r.ifr_v[0];
        if (ifioctl(fd, SIOCGIFNETMASK, name, &r) == 0) mask = r.ifr_v[0];
        struct ifaddrs *ifa = oneif(name, flags, addr, mask);
        if (!ifa) { err = ENOMEM; break; }
        *tail = ifa;
        tail = &ifa->ifa_next;
    }
    close(fd);
    if (err) {
        freeifaddrs(head);
        errno = err;
        return -1;
    }
    *out = head;
    return 0;
}

void freeifaddrs(struct ifaddrs *ifa)
{
    while (ifa) {
        struct ifaddrs *next = ifa->ifa_next;
        free(ifa);
        ifa = next;
    }
}
