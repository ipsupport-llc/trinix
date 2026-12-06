/* One virtual client per Slirp instance. DHCP never opens host sockets. */
#include "slirp.h"
#include <string.h>

enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, ACK = 5, NAK = 6, RELEASE = 7 };
static const uint8_t cookie[] = { 99, 130, 83, 99 };

struct request {
    int type;
    uint32_t wanted, server;
};

static int parse(const uint8_t *p, int len, struct request *r)
{
    for (int i = 0; i < len;) {
        int code = p[i++];
        if (code == 255) return r->type != 0;
        if (code == 0) continue;
        if (i == len) return 0;
        int size = p[i++];
        if (size > len - i) return 0;
        if (code == 53 && size == 1) r->type = p[i];
        if (code == 50 && size == 4) r->wanted = get32(p + i);
        if (code == 54 && size == 4) r->server = get32(p + i);
        i += size;
    }
    return 0;
}

static uint8_t *option(uint8_t *p, int code, uint32_t val)
{
    *p++ = (uint8_t)code;
    *p++ = 4;
    put32(p, val);
    return p + 4;
}

void dhcp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *msg, int n)
{
    if (!s->lease_seconds || n < 241 || msg[0] != 1 || msg[1] != 1 || msg[2] != 6 ||
        memcmp(msg + 28, s->gmac, 6) || memcmp(msg + 236, cookie, sizeof cookie) ||
        (src != 0 && src != GUEST_IP)) return;
    struct request r = {0};
    if (!parse(msg + 240, n - 240, &r) || (r.server && r.server != GW_IP)) return;

    uint32_t client = get32(msg + 12);
    if (r.type == RELEASE) {
        if (client == GUEST_IP && src == GUEST_IP && r.server == GW_IP) s->lease_until = 0;
        return;
    }

    int reply;
    if (r.type == DISCOVER && !client) reply = OFFER;
    else if (r.type == REQUEST) {
        if (client) {
            if (client != GUEST_IP || src != client || r.server || r.wanted) return;
            reply = s->lease_until > slirp_now() || dst == UINT32_MAX ? ACK : NAK;
        } else reply = r.wanted == GUEST_IP ? ACK : NAK;
        if (reply == ACK) s->lease_until = slirp_now() + s->lease_seconds * 1000.0;
    } else return;

    uint8_t pkt[308] = {0}, *b = pkt + 8, *p = b + 240;
    put16(pkt, 67);
    put16(pkt + 2, 68);
    put16(pkt + 4, sizeof pkt);
    b[0] = 2;
    b[1] = 1;
    b[2] = 6;
    memcpy(b + 4, msg + 4, 4);
    memcpy(b + 10, msg + 10, 2);
    put32(b + 16, reply == NAK ? 0 : GUEST_IP);
    memcpy(b + 28, msg + 28, 6);
    memcpy(b + 236, cookie, sizeof cookie);
    *p++ = 53; *p++ = 1; *p++ = (uint8_t)reply;
    p = option(p, 54, GW_IP);
    if (reply != NAK) {
        p = option(p, 51, s->lease_seconds);
        p = option(p, 1, UINT32_C(0xffffff00));
        p = option(p, 3, GW_IP);
        p = option(p, 6, DNS_IP);
    }
    *p = 255;
    uint32_t target = reply == NAK || (msg[10] & 128) ? UINT32_MAX : GUEST_IP;
    ip_out(s, GW_IP, target, 17, pkt, sizeof pkt);
}
