/* tcp.c - the gateway's TCP (docs/NET.md). The guest's connections end
 * here: each one is paired with a host socket, and the bytes are copied
 * between the two. Towards the guest this is a small TCP: handshake,
 * sequence numbers, the guest's window, FIN, RST, retransmission after
 * 200 ms, MSS as the only option. Port forwards (-N) are connections
 * the gateway opens towards the guest. */
#include "slirp.h"
#include <stdlib.h>
#include <string.h>

#define SBUF    65536         /* host -> guest, not yet acknowledged by the guest */
#define RBUF    65535         /* guest -> host, not yet taken by the host socket */
#define RTO_MS  200
#define TRIES   15            /* retransmissions before giving up (backoff to 1.6 s) */
#define TCP_MAX 256

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0        /* macOS: SO_NOSIGPIPE instead (sock_nonblock) */
#endif

enum { F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16 };
enum { T_CONNECTING, T_SYNRCVD, T_SYNSENT, T_EST };

struct Tcp {
    Tcp     *next;
    int      fd, state, dead, abort;
    uint32_t rip;                       /* the remote end's address as the guest sees it */
    uint16_t rport, gport;
    uint32_t iss, snd_una, snd_nxt, snd_max, rcv_nxt, wnd;
    int      mss;
    uint8_t *sbuf, *rbuf;               /* sbuf[0] is the byte at snd_una */
    int      slen, rlen, lastwin;
    int      host_eof, fin_sent, fin_acked, guest_fin, shut_wr;
    double   rto;                       /* retransmit time, 0 = nothing in flight */
    int      tries;
};

struct Lsn { Lsn *next; int fd; uint16_t gport; };

#define SEQ_LT(a, b) ((int32_t)((a) - (b)) < 0)
#define SEQ_LE(a, b) ((int32_t)((a) - (b)) <= 0)

/* a segment from the gateway's end of c */
static void seg_out(Slirp *s, Tcp *c, uint32_t seq, int flags, const uint8_t *d, int len)
{
    uint8_t b[24 + MSS];
    int hl = flags & F_SYN ? 24 : 20, win = RBUF - c->rlen;
    put16(b, c->rport);
    put16(b + 2, c->gport);
    put32(b + 4, seq);
    put32(b + 8, flags & F_ACK ? c->rcv_nxt : 0);
    b[12] = (uint8_t)(hl / 4 << 4);
    b[13] = (uint8_t)flags;
    put16(b + 14, (uint32_t)win);
    put32(b + 16, 0);
    if (hl == 24) { b[20] = 2; b[21] = 4; put16(b + 22, MSS); }
    if (len) memcpy(b + hl, d, (size_t)len);
    c->lastwin = win;
    ip_out(s, c->rip, GUEST_IP, 6, b, hl + len);
}

/* RST for a segment that belongs to no connection */
static void rst_out(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *seg, int dlen)
{
    uint8_t b[20];
    int fl = seg[13];
    memset(b, 0, sizeof b);
    put16(b, get16(seg + 2));
    put16(b + 2, get16(seg));
    if (fl & F_ACK) { put32(b + 4, get32(seg + 8)); b[13] = F_RST; }
    else {
        put32(b + 8, get32(seg + 4) + (uint32_t)dlen + !!(fl & F_SYN) + !!(fl & F_FIN));
        b[13] = F_RST | F_ACK;
    }
    b[12] = 5 << 4;
    ip_out(s, dst, src, 6, b, 20);
}

static int mss_opt(const uint8_t *seg, int hl)
{
    for (int i = 20; i < hl; ) {
        if (seg[i] == 0) break;
        if (seg[i] == 1) { i++; continue; }
        if (i + 1 >= hl || seg[i + 1] < 2) break;
        if (seg[i] == 2 && seg[i + 1] == 4 && i + 4 <= hl) {
            int m = get16(seg + i + 2);
            return m < 64 ? 64 : m > MSS ? MSS : m;
        }
        i += seg[i + 1];
    }
    return 536;
}

static int events(Tcp *c)
{
    if (c->dead) return 0;
    if (c->state == T_CONNECTING) return POLLOUT;
    if (c->state != T_EST) return 0;
    return (c->slen < SBUF && !c->host_eof ? POLLIN : 0) | (c->rlen ? POLLOUT : 0);
}

static void reset(Slirp *s, Tcp *c)          /* abort both ends */
{
    if (c->dead) return;
    seg_out(s, c, c->snd_nxt, F_RST | F_ACK, NULL, 0);
    c->dead = c->abort = 1;
    s->changed = 1;
}

static void arm(Slirp *s, Tcp *c)
{
    if (!c->rto) s->changed = 1;
    c->rto = slirp_now() + (RTO_MS << (c->tries < 3 ? c->tries : 3));
}

/* send what the guest's window allows, then our FIN once the host is done */
static void output(Slirp *s, Tcp *c)
{
    if (c->state != T_EST || c->dead) return;
    int off = (int)(c->snd_nxt - c->snd_una), wnd = (int)c->wnd;
    while (off < c->slen && off < wnd) {
        int n = c->slen - off;
        if (n > c->mss) n = c->mss;
        if (n > wnd - off) n = wnd - off;
        seg_out(s, c, c->snd_una + (uint32_t)off, F_ACK | F_PSH, c->sbuf + off, n);
        off += n;
    }
    if (off <= c->slen) c->snd_nxt = c->snd_una + (uint32_t)off;
    if (c->host_eof && !c->fin_sent && off == c->slen) {
        seg_out(s, c, c->snd_nxt, F_FIN | F_ACK, NULL, 0);
        c->snd_nxt++;
        c->fin_sent = 1;
    }
    if (SEQ_LT(c->snd_max, c->snd_nxt)) c->snd_max = c->snd_nxt;
    /* the timer also probes a window the guest has closed on pending data */
    if (!c->rto && (c->snd_una != c->snd_max || (off < c->slen && off >= wnd))) arm(s, c);
}

static void check_close(Slirp *s, Tcp *c)
{
    if (!c->dead && c->guest_fin && c->shut_wr && c->fin_acked) { c->dead = 1; s->changed = 1; }
}

/* write what the guest sent to the host socket; tell the guest when
 * its window opens again */
static void host_flush(Slirp *s, Tcp *c)
{
    int moved = 0;
    while (c->rlen > 0) {
        ssize_t n = send(c->fd, (const void *)c->rbuf, (size_t)c->rlen, MSG_NOSIGNAL);
        if (n < 0 && sock_again()) break;
        if (n <= 0) { reset(s, c); return; }
        memmove(c->rbuf, c->rbuf + n, (size_t)(c->rlen - n));
        c->rlen -= (int)n;
        moved = 1;
    }
    if (c->guest_fin && !c->rlen && !c->shut_wr) { shutdown(c->fd, SHUT_WR); c->shut_wr = 1; }
    if (moved && c->lastwin < RBUF / 2 && RBUF - c->rlen >= RBUF / 2) seg_out(s, c, c->snd_nxt, F_ACK, NULL, 0);
    check_close(s, c);
}

static Tcp *tcp_new(Slirp *s, int fd, uint32_t rip, uint16_t rport, uint16_t gport, int state)
{
    int n = 0;
    for (Tcp *c = s->tcp; c; c = c->next) n++;
    if (n >= TCP_MAX) return NULL;
    Tcp *c = calloc(1, sizeof *c);
    c->sbuf = malloc(SBUF);
    c->rbuf = malloc(RBUF);
    c->fd = fd;
    c->rip = rip;
    c->rport = rport;
    c->gport = gport;
    c->state = state;
    c->mss = 536;
    static uint32_t nconn;
    c->iss = (uint32_t)((uint64_t)(slirp_now() * 250.0) + 64000u * ++nconn) * 2654435761u;
    c->snd_una = c->snd_nxt = c->snd_max = c->iss;
    c->next = s->tcp;
    s->tcp = c;
    s->changed = 1;
    return c;
}

static void syn_out(Slirp *s, Tcp *c, int flags)
{
    seg_out(s, c, c->iss, flags, NULL, 0);
    c->snd_nxt = c->snd_max = c->iss + 1;
    arm(s, c);
}

/* a SYN from the guest: connect to the host side first */
static void tcp_open(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *seg, int hl)
{
    struct sockaddr_in a;
    if (dst == DNS_IP && !s->dns) { rst_out(s, src, dst, seg, 0); return; }
    int fd = sock_open(SOCK_STREAM, 0);
    if (fd < 0) { rst_out(s, src, dst, seg, 0); return; }
    sock_nonblock(fd);
    host_addr(s, dst, get16(seg + 2), &a);
    int r = connect(fd, (struct sockaddr *)&a, sizeof a);
    Tcp *c = r == 0 || sock_connecting() ? tcp_new(s, fd, dst, get16(seg + 2), get16(seg), T_CONNECTING) : NULL;
    if (!c) { sock_close(fd); rst_out(s, src, dst, seg, 0); return; }
    c->rcv_nxt = get32(seg + 4) + 1;
    c->wnd = get16(seg + 14);
    c->mss = mss_opt(seg, hl);
    if (r == 0) { c->state = T_SYNRCVD; syn_out(s, c, F_SYN | F_ACK); }
}

void tcp_input(Slirp *s, uint32_t src, uint32_t dst, const uint8_t *seg, int len)
{
    int hl = (seg[12] >> 4) * 4, fl = seg[13];
    if (hl < 20 || hl > len) return;
    uint16_t gport = get16(seg), rport = get16(seg + 2);
    uint32_t seq = get32(seg + 4), ack = get32(seg + 8);
    const uint8_t *d = seg + hl;
    int dl = len - hl;
    Tcp *c;
    for (c = s->tcp; c; c = c->next)
        if (!c->dead && c->rip == dst && c->rport == rport && c->gport == gport) break;
    if (!c) {
        if (fl & F_RST) return;
        if ((fl & (F_SYN | F_ACK)) == F_SYN) tcp_open(s, src, dst, seg, hl);
        else rst_out(s, src, dst, seg, dl);
        return;
    }
    int ev = events(c);
    double rto = c->rto;
    if (fl & F_RST) { c->dead = c->abort = 1; s->changed = 1; return; }
    if (c->state == T_CONNECTING) return;                  /* a repeated SYN */
    if (c->state == T_SYNSENT) {                           /* a port forward */
        if ((fl & (F_SYN | F_ACK)) != (F_SYN | F_ACK) || ack != c->iss + 1) return;
        c->rcv_nxt = seq + 1;
        c->mss = mss_opt(seg, hl);
        c->snd_una = ack;
        c->state = T_EST;
        c->tries = 0;
        c->rto = 0;
        c->wnd = get16(seg + 14);
        seg_out(s, c, c->snd_nxt, F_ACK, NULL, 0);
        s->changed = 1;
        return;
    }
    if (fl & F_SYN) {                                      /* our SYN-ACK was lost */
        if (c->state == T_SYNRCVD && seq + 1 == c->rcv_nxt) seg_out(s, c, c->iss, F_SYN | F_ACK, NULL, 0);
        return;
    }
    if (!(fl & F_ACK)) return;
    if (c->state == T_SYNRCVD) {
        if (ack != c->iss + 1) { rst_out(s, src, dst, seg, dl); return; }
        c->state = T_EST;
        c->snd_una = ack;
        c->tries = 0;
        c->rto = 0;
    }
    c->wnd = get16(seg + 14);
    if (SEQ_LT(c->snd_una, ack) && SEQ_LE(ack, c->snd_max)) {
        uint32_t n = ack - c->snd_una;
        if (n > (uint32_t)c->slen) { c->fin_acked = c->fin_sent = 1; n = (uint32_t)c->slen; }  /* and our FIN */
        memmove(c->sbuf, c->sbuf + n, (size_t)c->slen - n);
        c->slen -= (int)n;
        c->snd_una = ack;
        if (SEQ_LT(c->snd_nxt, c->snd_una)) c->snd_nxt = c->snd_una;
        c->tries = 0;
        c->rto = 0;
        if (c->snd_una != c->snd_max) arm(s, c);
    }
    if (dl > 0 || (fl & F_FIN)) {
        uint32_t end = seq + (uint32_t)dl;
        if (SEQ_LE(seq, c->rcv_nxt) && SEQ_LT(c->rcv_nxt, end)) {
            int skip = (int)(c->rcv_nxt - seq), take = dl - skip;
            if (take > RBUF - c->rlen) take = RBUF - c->rlen;
            memcpy(c->rbuf + c->rlen, d + skip, (size_t)take);
            c->rlen += take;
            c->rcv_nxt += (uint32_t)take;
        }
        if ((fl & F_FIN) && c->rcv_nxt == end && !c->guest_fin) { c->rcv_nxt++; c->guest_fin = 1; }
        seg_out(s, c, c->snd_nxt, F_ACK, NULL, 0);
        host_flush(s, c);
    }
    output(s, c);
    check_close(s, c);
    if (events(c) != ev || (!rto && c->rto)) s->changed = 1;
}

/* listen on the host's 127.0.0.1:hostport (0: a free one) for guestport;
 * the port listened on, or 0 */
int tcp_listen(Slirp *s, int hostport, int guestport)
{
    struct sockaddr_in a;
    host_socklen alen = sizeof a;
    int fd = sock_open(SOCK_STREAM, 0);
    if (fd < 0) return 0;
#ifndef _WIN32                        /* on Windows it would let another program take the port */
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
    host_addr(s, GW_IP, (uint16_t)hostport, &a);
    if (hostport < 0 || hostport > 65535 || bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 16) ||
        getsockname(fd, (struct sockaddr *)&a, &alen)) {
        sock_close(fd);
        return 0;
    }
    sock_nonblock(fd);
    Lsn *l = calloc(1, sizeof *l);
    l->fd = fd;
    l->gport = (uint16_t)guestport;
    l->next = s->lsn;
    s->lsn = l;
    return ntohs(a.sin_port);
}

static void tcp_close(Tcp *c)
{
    if (c->abort) {
        struct linger lg = { 1, 0 };
        setsockopt(c->fd, SOL_SOCKET, SO_LINGER, (const void *)&lg, sizeof lg);
    }
    sock_close(c->fd);
    free(c->sbuf);
    free(c->rbuf);
    free(c);
}

/* reap the closed connections, then fill the poll set from slot n */
int tcp_fds(Slirp *s, struct pollfd *pfd, int max, int n, double *next)
{
    for (Tcp **pc = &s->tcp; *pc; ) {
        Tcp *c = *pc;
        if (c->dead) { *pc = c->next; tcp_close(c); continue; }
        int ev = events(c);
        if (ev && n < max) {
            pfd[n].fd = c->fd;
            pfd[n].events = (short)ev;
            pfd[n].revents = 0;
            s->pobj[n] = c;
            s->pkind[n++] = K_TCP;
        }
        if (c->rto && c->rto < *next) *next = c->rto;
        pc = &c->next;
    }
    for (Lsn *l = s->lsn; l && n < max; l = l->next) {
        pfd[n].fd = l->fd;
        pfd[n].events = POLLIN;
        pfd[n].revents = 0;
        s->pobj[n] = l;
        s->pkind[n++] = K_LSN;
    }
    return n;
}

static void accept_fwd(Slirp *s, Lsn *l)
{
    int fd = sock_accept(l->fd);
    if (fd < 0) return;
    sock_nonblock(fd);
    for (int tries = 0; tries < 16384; tries++) {    /* a source port not in use */
        uint16_t p = s->eport;
        s->eport = s->eport == 65535 ? 49152 : s->eport + 1;
        Tcp *c;
        for (c = s->tcp; c; c = c->next)
            if (!c->dead && c->rip == GW_IP && c->rport == p && c->gport == l->gport) break;
        if (c) continue;
        if (!(c = tcp_new(s, fd, GW_IP, p, l->gport, T_SYNSENT))) break;
        syn_out(s, c, F_SYN);
        return;
    }
    sock_close(fd);
}

void tcp_event(Slirp *s, void *obj, int kind, int revents)
{
    if (kind == K_LSN) { accept_fwd(s, obj); return; }
    Tcp *c = obj;
    if (c->dead) return;
    if (c->state == T_CONNECTING) {
        int err = 0;
        host_socklen el = sizeof err;
        if (getsockopt(c->fd, SOL_SOCKET, SO_ERROR, (void *)&err, &el) || err) {
            seg_out(s, c, 0, F_RST | F_ACK, NULL, 0);
            c->dead = 1;
            return;
        }
        c->state = T_SYNRCVD;
        syn_out(s, c, F_SYN | F_ACK);
        return;
    }
    if (c->state != T_EST) return;
    if ((revents & (POLLIN | POLLHUP | POLLERR)) && c->slen < SBUF && !c->host_eof) {
        ssize_t n = recv(c->fd, (void *)(c->sbuf + c->slen), (size_t)(SBUF - c->slen), 0);
        if (n > 0) c->slen += (int)n;
        else if (n == 0) c->host_eof = 1;
        else if (!sock_again()) { reset(s, c); return; }
        output(s, c);
    }
    if (revents & POLLOUT) host_flush(s, c);
    check_close(s, c);
}

void tcp_timers(Slirp *s, double now)
{
    for (Tcp *c = s->tcp; c; c = c->next) {
        if (c->dead || !c->rto || now < c->rto) continue;
        if (++c->tries > TRIES) { reset(s, c); continue; }
        c->rto = 0;
        if (c->state == T_SYNRCVD) syn_out(s, c, F_SYN | F_ACK);
        else if (c->state == T_SYNSENT) syn_out(s, c, F_SYN);
        else if (c->state == T_EST) {
            c->snd_nxt = c->snd_una;           /* go back to the first unacknowledged byte */
            c->fin_sent = 0;
            if (c->wnd == 0 && c->slen) {      /* probe a closed window with one byte */
                seg_out(s, c, c->snd_una, F_ACK, c->sbuf, 1);
                c->snd_nxt = c->snd_una + 1;
                if (SEQ_LT(c->snd_max, c->snd_nxt)) c->snd_max = c->snd_nxt;
                c->tries--;
                arm(s, c);
            } else output(s, c);
        }
    }
}

/* kill -USR1 (nic.c): a line a connection, for a transfer that stalls.
 * slen: bytes from the host not yet acknowledged by the guest; wnd:
 * the guest's window; una/nxt/max from iss; rto: ms until the timer */
void tcp_dump(Slirp *s, FILE *f)
{
    double now = slirp_now();
    int n = 0;
    for (Tcp *c = s->tcp; c; c = c->next, n++)
        fprintf(f, "tcp %u.%u.%u.%u:%u <- guest:%u state %d%s%s slen %d rlen %d wnd %u mss %d una %u nxt %u max %u "
                "tries %d rto %.0f host_eof %d fin_sent %d fin_acked %d guest_fin %d shut_wr %d\n",
                c->rip >> 24, c->rip >> 16 & 255, c->rip >> 8 & 255, c->rip & 255, c->rport, c->gport, c->state,
                c->dead ? " dead" : "", c->abort ? " abort" : "", c->slen, c->rlen, c->wnd, c->mss,
                c->snd_una - c->iss, c->snd_nxt - c->iss, c->snd_max - c->iss, c->tries,
                c->rto ? c->rto - now : -1.0, c->host_eof, c->fin_sent, c->fin_acked, c->guest_fin, c->shut_wr);
    fprintf(f, "%d tcp connections\n", n);
}

void tcp_free_all(Slirp *s)
{
    while (s->tcp) { Tcp *c = s->tcp; s->tcp = c->next; tcp_close(c); }
    while (s->lsn) { Lsn *l = s->lsn; s->lsn = l->next; sock_close(l->fd); free(l); }
}
