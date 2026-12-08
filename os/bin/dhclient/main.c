/* IPv4 address acquisition and lease maintenance. */
#include "dhcp.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <syslog.h>
#include <unistd.h>

static char *iface;
static int netfd, ctlfd, stopping;
static struct sockaddr_un control;
static struct lease current;
static long acquired;
static unsigned char random_bytes[5];
static int randomfd;

static long seconds(void) { return uptime() / 1000; }

static int request(int op, struct ifreq *r)
{
    strcpy(r->ifr_name, iface);
    return ioctl(netfd, op, r);
}

static int set(int op, long value)
{
    struct ifreq r;
    memset(&r, 0, sizeof r);
    r.ifr_v[0] = value;
    return request(op, &r);
}

static char *ip(long value)
{
    struct in_addr addr;
    addr.s_addr = htonl((in_addr_t)value);
    return inet_ntoa(addr);
}

static int resolver(const struct lease *l)
{
    char stamp[48], existing[64], temp[] = "/etc/resolv.conf.XXXXXX";
    snprintf(stamp, sizeof stamp, "# dhclient %s\n", iface);
    int lock = open("/var/run/dhclient-resolver.lock", O_CREAT | O_WRONLY, 0600);
    if (lock < 0) return -1;
    int rc = -1;
    if (flock(lock, LOCK_EX) < 0) goto out;
    if (!l) {
        FILE *f = fopen("/etc/resolv.conf", "r");
        if (!f) { rc = errno == ENOENT ? 0 : -1; goto out; }
        int ours = fgets(existing, sizeof existing, f) && !strcmp(stamp, existing);
        fclose(f);
        rc = ours ? unlink("/etc/resolv.conf") : 0;
        goto out;
    }
    int fd = mkstemp(temp);
    if (fd < 0) goto out;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(temp); goto out; }
    int ok = fchmod(fd, 0644) == 0 && fputs(stamp, f) >= 0;
    for (int i = 0; i < DHCP_DNS_MAX && ok; i++)
        if (l->dns[i]) ok = fprintf(f, "nameserver %s\n", ip(l->dns[i])) >= 0;
    if (fclose(f) < 0) ok = 0;
    if (ok) rc = rename(temp, "/etc/resolv.conf");
    if (rc < 0) unlink(temp);
out:
    close(lock);
    return rc;
}

static void clear_gateway(long old)
{
    struct ifreq r;
    if (old && request(SIOCGRTGW, &r) == 0 && r.ifr_v[0] == old) set(SIOCSRTGW, 0);
}

static void forget(void)
{
    if (!current.addr) return;
    struct ifreq r;
    if (request(SIOCGIFADDR, &r) == 0 && r.ifr_v[0] == current.addr) {
        clear_gateway(current.gateway);
        set(SIOCSIFADDR, 0);
        set(SIOCSIFNETMASK, 0);
    }
    if (resolver(0) < 0) syslog(LOG_WARNING, "%s: could not remove lease DNS settings", iface);
    memset(&current, 0, sizeof current);
}

static int apply(struct lease *l, long sent, char *action)
{
    if (!l->mask) {
        if (l->addr < 2147483648L) l->mask = 4278190080L;
        else if (l->addr < 3221225472L) l->mask = 4294901760L;
        else l->mask = 4294967040L;
    }
    if (!l->t1 || !l->t2 || l->t1 >= l->t2 || l->t2 >= l->seconds) {
        l->t1 = l->seconds / 2;
        l->t2 = l->seconds - (l->seconds + 7) / 8;
    }
    if (set(SIOCSIFNETMASK, l->mask) < 0 || set(SIOCSIFADDR, l->addr) < 0) return -1;
    if (!l->gateway) clear_gateway(current.gateway);
    current = *l;
    if ((l->gateway && set(SIOCSRTGW, l->gateway) < 0) || resolver(l) < 0) {
        forget();
        return -1;
    }
    acquired = sent;
    syslog(LOG_INFO, "%s: %s %s for %ld seconds", iface, action, ip(l->addr), l->seconds);
    return 0;
}

static int new_xid(void)
{
    if (read(randomfd, random_bytes, sizeof random_bytes) != sizeof random_bytes) {
        syslog(LOG_ERR, "%s: cannot read /dev/urandom", iface);
        return -1;
    }
    memcpy(xid, random_bytes, sizeof xid);
    return 0;
}

/* The local control socket can interrupt every state, including retries. */
static int wait_input(long limit, int network)
{
    while (!stopping) {
        long left = limit - uptime();
        if (left <= 0) return 0;
        struct pollfd p[2];
        p[0].fd = ctlfd;
        p[0].events = POLLIN;
        p[1].fd = netfd;
        p[1].events = POLLIN;
        int n = poll(p, network ? 2 : 1, left > 30000 ? 30000 : (int)left);
        if (n < 0) {
            if (errno == EINTR) continue;
            stopping = 1;
        } else if (p[0].revents) stopping = 1;
        else if (network && p[1].revents) return 1;
    }
    return 0;
}

static void wait_until(long deadline)
{
    while (!stopping) {
        long now = uptime();
        long left = deadline - now / 1000;
        if (left <= 0) return;
        if (left > 30) left = 30;
        wait_input(now - now % 1000 + left * 1000, 0);
    }
}

static int reply_until(long until, int want, long server, long addr, struct lease *l)
{
    while (wait_input(until, 1)) {
        int type = dhcp_recv(netfd, l);
        if (!type || (server && l->server != server)) continue;
        if (type == DHCP_NAK && want == DHCP_ACK) return -1;
        if (type == want && (!addr || addr == l->addr)) return 1;
    }
    return 0;
}

static int acquire(void)
{
    if (new_xid() < 0) return -1;
    long start = seconds();
    struct lease offer, ack;
    for (int i = 0, wait = 1000; i < 3 && !stopping; i++, wait *= 2) {
        long now = uptime();
        dhcp_send(netfd, DHCP_DISCOVER, DHCP_BROADCAST, 0, 0, seconds() - start);
        if (reply_until(now + wait + random_bytes[4], DHCP_OFFER, 0, 0, &offer) != 1) continue;
        for (int j = 0, delay = 1000; j < 3 && !stopping; j++, delay *= 2) {
            long sent = uptime();
            dhcp_send(netfd, DHCP_REQUEST, DHCP_BROADCAST, 0, &offer, seconds() - start);
            int r = reply_until(sent + delay + random_bytes[4], DHCP_ACK, offer.server, offer.addr, &ack);
            if (r < 0) break;
            if (r > 0) return apply(&ack, sent / 1000, "bound");
        }
    }
    if (!stopping) syslog(LOG_WARNING, "%s: no DHCP lease (timed out)", iface);
    return -1;
}

static int extend(long end, long dest, long server, char *action)
{
    struct lease l;
    long start = seconds();
    while (!stopping && seconds() < end) {
        long sent = uptime();
        dhcp_send(netfd, DHCP_REQUEST, dest, current.addr, 0, seconds() - start);
        long delay = (end - seconds()) / 2;
        if (delay < 1) delay = 1;
        if (delay > 60) delay = 60;
        long until = sent + delay * 1000;
        long left = end - sent / 1000;
        if (left <= delay) until = sent - sent % 1000 + left * 1000;
        int r = reply_until(until, DHCP_ACK, server, current.addr, &l);
        if (r < 0) return -1;
        if (r > 0) return apply(&l, sent / 1000, action) == 0 ? 1 : -1;
    }
    return 0;
}

static void maintain(void)
{
    while (!stopping) {
        if (!current.addr) {
            if (acquire() < 0) wait_input(uptime() + 30000, 0);
            continue;
        }
        if (current.seconds == DHCP_BROADCAST) {
            wait_input(uptime() + 30000, 0);
            continue;
        }
        long expires = acquired + current.seconds;
        long rebind = acquired + current.t2;
        long renew = acquired + current.t1;
        wait_until(renew);
        if (stopping) break;
        if (new_xid() < 0) break;
        int r = extend(rebind, current.server, current.server, "renewed");
        if (!r && !stopping)
            r = extend(expires, DHCP_BROADCAST, 0, "rebound");
        if (stopping || r > 0) continue;
        syslog(LOG_WARNING, "%s: lease expired or refused", iface);
        forget();
    }
}

static int release(int lock)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    for (int i = 0; i < 300; i++) {
        if (flock(lock, LOCK_EX | LOCK_NB) == 0) return 0;
        /* Startup can hold the lock before its control socket is bound. */
        if (sendto(fd, "r", 1, 0, (struct sockaddr *)&control, SUN_LEN(&control)) == 1) {
            for (; i < 300; i++) {
                if (flock(lock, LOCK_EX | LOCK_NB) == 0) return 0;
                msleep(10);
            }
            break;
        }
        msleep(10);
    }
    errno = ETIMEDOUT;
    return -1;
}

static int start(void)
{
    struct ifreq r;
    netfd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (netfd < 0 || request(SIOCGIFHWADDR, &r) < 0) return -1;
    for (int i = 0; i < 6; i++) mac[i] = r.ifr_v[i];
    if (request(SIOCDHCP, &r) < 0) return -1;
    ctlfd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (ctlfd < 0) return -1;
    unlink(control.sun_path);
    int mode = umask(077);
    int rc = bind(ctlfd, (struct sockaddr *)&control, SUN_LEN(&control));
    umask(mode);
    if (rc < 0) return -1;
    if (request(SIOCGIFFLAGS, &r) < 0 ||
        set(SIOCSIFFLAGS, r.ifr_v[0] | IFF_UP) < 0 ||
        set(SIOCSIFADDR, 0) < 0) return -1;
    randomfd = open("/dev/urandom", O_RDONLY);
    if (randomfd < 0) return -1;
    if (acquire() < 0) return 1;
    if (daemon(0, 0) < 0) return -1;
    maintain();
    if (current.addr) {
        if (dhcp_send(netfd, DHCP_RELEASE, current.server, current.addr, &current, 0) < 0)
            syslog(LOG_WARNING, "%s: could not send DHCPRELEASE", iface);
        else syslog(LOG_INFO, "%s: released %s", iface, ip(current.addr));
    }
    forget();
    return 0;
}

int main(int argc, char **argv)
{
    int releasing = argc == 3 && !strcmp(argv[1], "-r");
    iface = argc == 2 || releasing ? argv[argc - 1] : "";
    if (!*iface || strlen(iface) >= IFNAMSIZ) goto usage;
    for (char *p = iface; *p; p++)
        if (!isalnum(*p) && *p != '_' && *p != '-') goto usage;
    if (geteuid()) { fprintf(stderr, "dhclient: must be root\n"); return 1; }
    openlog("dhclient", LOG_PID, LOG_DAEMON);
    char lockpath[64];
    snprintf(lockpath, sizeof lockpath, "/var/run/dhclient.%s.lock", iface);
    control.sun_family = AF_UNIX;
    snprintf(control.sun_path, sizeof control.sun_path, "/var/run/dhclient.%s.sock", iface);
    int lock = open(lockpath, O_WRONLY | O_CREAT, 0600);
    if (lock < 0) { perror("dhclient: lock"); return 1; }
    if (releasing) {
        if (release(lock) == 0) return 0;
        perror("dhclient: release");
        return 1;
    }
    if (flock(lock, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr, "dhclient: %s: client already running or lock unavailable\n", iface);
        return 1;
    }
    int result = start();
    if (result < 0) {
        perror("dhclient");
        forget();
    }
    unlink(control.sun_path);
    return result != 0;
usage:
    fprintf(stderr, "usage: dhclient [-r] interface\n");
    return 2;
}
