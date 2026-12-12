/* iftest - if_nametoindex, if_indextoname and getifaddrs, for the
 * tcpdump suite: eth0 configured, lo present, every listed interface
 * resolves both ways, bad names and indexes fail as POSIX says. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <stdio.h>
#include <string.h>

static int bad = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("iftest FAILED: %s\n", msg); bad = 1; } } while (0)

int main(void)
{
    char name[IFNAMSIZ];
    struct ifaddrs *all, *ifa;
    int lo = 0, eth = 0, n = 0;
    unsigned ei = if_nametoindex("eth0");
    CHECK(ei != 0, "eth0 has no index");
    CHECK(if_indextoname(ei, name) == name && !strcmp(name, "eth0"), "eth0 index does not name eth0");
    CHECK(if_nametoindex("nosuch0") == 0, "a bad name has an index");
    CHECK(if_indextoname(63, name) == 0, "a bad index has a name");
    CHECK(getifaddrs(&all) == 0, "getifaddrs failed");
    for (ifa = all; ifa; ifa = ifa->ifa_next) {
        unsigned x;
        n++;
        CHECK(if_nametoindex(ifa->ifa_name) != 0, "a listed interface has no index");
        x = if_nametoindex(ifa->ifa_name);
        CHECK(x && if_indextoname(x, name) && !strcmp(name, ifa->ifa_name), "name/index mismatch");
        if (!strcmp(ifa->ifa_name, "lo")) {
            lo = 1;
            CHECK(ifa->ifa_flags & IFF_LOOPBACK, "lo is not loopback");
        }
        if (!strcmp(ifa->ifa_name, "eth0")) {
            struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
            eth = 1;
            CHECK(sin && sin->sin_family == AF_INET && ntohl(sin->sin_addr.s_addr) == 0x0a00020f, "eth0 is not 10.0.2.15");
            CHECK(ifa->ifa_netmask && ntohl(((struct sockaddr_in *)ifa->ifa_netmask)->sin_addr.s_addr) == 0xffffff00,
                  "eth0 is not /24");
        }
    }
    freeifaddrs(all);
    CHECK(lo, "lo is not listed");
    CHECK(eth, "eth0 is not listed");
    CHECK(n >= 2, "fewer than two interfaces");
    if (!bad) printf("iftest ok\n");
    return bad;
}
