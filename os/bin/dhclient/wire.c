/* DHCP over BOOTP. Wire octets occupy one char on either machine. */
#include "dhcp.h"
#include <netinet/in.h>
#include <sys/socket.h>
#include <string.h>

unsigned char mac[6], xid[4];
static unsigned char cookie[4] = { 99, 130, 83, 99 };

static long read32(const unsigned char *p)
{
    return ((p[0] * 256L + p[1]) * 256 + p[2]) * 256 + p[3];
}

static void write32(unsigned char *p, long n)
{
    for (int i = 3; i >= 0; i--) { p[i] = n % 256; n /= 256; }
}

static unsigned char *option32(unsigned char *p, int code, long value)
{
    *p++ = code;
    *p++ = 4;
    write32(p, value);
    return p + 4;
}

int dhcp_send(int fd, int type, long dest, long client, const struct lease *offer, long secs)
{
    unsigned char msg[300], *p = msg + 240;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(67);
    to.sin_addr.s_addr = htonl((in_addr_t)dest);
    memset(msg, 0, sizeof msg);
    msg[0] = 1;
    msg[1] = 1;
    msg[2] = 6;
    memcpy(msg + 4, xid, sizeof xid);
    if (secs > 65535) secs = 65535;
    msg[8] = secs / 256;
    msg[9] = secs % 256;
    if (!client) msg[10] = 128;        /* request broadcast before configuring the address */
    write32(msg + 12, client);
    memcpy(msg + 28, mac, sizeof mac);
    memcpy(msg + 236, cookie, sizeof cookie);
    *p++ = 53; *p++ = 1; *p++ = type;
    *p++ = 61; *p++ = 7; *p++ = 1;
    memcpy(p, mac, sizeof mac);
    p += sizeof mac;
    if (offer) {
        p = option32(p, 54, offer->server);
        if (type == DHCP_REQUEST) p = option32(p, 50, offer->addr);
    }
    if (type != DHCP_RELEASE) {
        *p++ = 55; *p++ = 5;
        *p++ = 1; *p++ = 3; *p++ = 6; *p++ = 58; *p++ = 59;
        *p++ = 57; *p++ = 2; *p++ = 5; *p++ = 192;    /* 1472 octets */
    }
    *p = 255;
    return sendto(fd, msg, sizeof msg, 0, (struct sockaddr *)&to, sizeof to) == sizeof msg ? 0 : -1;
}

struct reply {
    struct lease data;
    int type, overload, dns_count;
};

static int options(const unsigned char *p, int n, struct reply *r, int main)
{
    /* Options may also appear in file and sname (RFC 2132 option 52). */
    for (int at = 0; at < n;) {
        int code = p[at++];
        if (code == 255) return 1;
        if (code == 0) continue;
        if (at == n) return 0;
        int len = p[at++];
        if (len > n - at) return 0;
        const unsigned char *v = p + at;
        at += len;
        if (code == 53 && len == 1 && main) r->type = v[0];
        else if (code == 52 && len == 1 && main) r->overload = v[0];
        else if (code == 1 && len == 4) r->data.mask = read32(v);
        else if (code == 3 && len >= 4 && len % 4 == 0) r->data.gateway = read32(v);
        else if (code == 6 && len >= 4 && len % 4 == 0) {
            for (int i = 0; i < len && r->dns_count < DHCP_DNS_MAX; i += 4)
                r->data.dns[r->dns_count++] = read32(v + i);
        } else if (code == 51 && len == 4) r->data.seconds = read32(v);
        else if (code == 54 && len == 4) r->data.server = read32(v);
        else if (code == 58 && len == 4) r->data.t1 = read32(v);
        else if (code == 59 && len == 4) r->data.t2 = read32(v);
    }
    return 0;
}

int dhcp_recv(int fd, struct lease *lease)
{
    unsigned char msg[1472];
    int n = recv(fd, msg, sizeof msg, 0);
    if (n < 241 || msg[0] != 2 || msg[1] != 1 || msg[2] != 6 ||
        memcmp(msg + 4, xid, sizeof xid) || memcmp(msg + 28, mac, sizeof mac) ||
        memcmp(msg + 236, cookie, sizeof cookie)) return 0;
    struct reply r;
    memset(&r, 0, sizeof r);
    if (!options(msg + 240, n - 240, &r, 1) || r.overload > 3 ||
        (r.overload % 2 && !options(msg + 108, 128, &r, 0)) ||
        (r.overload / 2 && !options(msg + 44, 64, &r, 0))) return 0;
    r.data.addr = read32(msg + 16);
    if (!r.data.server || r.data.server >= DHCP_BROADCAST) return 0;
    if (r.type != DHCP_NAK &&
        (!r.data.addr || r.data.addr >= 3758096384L || !r.data.seconds)) return 0;
    long hosts = DHCP_BROADCAST - r.data.mask;
    while (hosts % 2) hosts /= 2;
    if (hosts) return 0;               /* reject noncontiguous masks */
    *lease = r.data;
    return r.type;
}
