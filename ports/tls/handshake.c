/* handshake.c - the TLS 1.3 client handshake (RFC 8446 4) with an
 * X25519 key share, application data, KeyUpdate and close_notify. */
#include "tlsint.h"
#include "curve25519.h"
#include <stdio.h>

void genrandom(unsigned char *buf, unsigned int len);

void tls_random(unsigned char *buf, long n) { genrandom(buf, (unsigned int)n); }

static const unsigned char hrr_random[32] = {
    0xcf, 0x21, 0xad, 0x74, 0xe5, 0x9a, 0x61, 0x11, 0xbe, 0x1d, 0x8c, 0x02, 0x1e, 0x65, 0xb8, 0x91,
    0xc2, 0xa2, 0x11, 0x16, 0x7a, 0xbb, 0x8c, 0x5e, 0x07, 0x9e, 0x09, 0xe2, 0xc8, 0xa8, 0x33, 0x9c
};
static const int schemes[] = { 0x0403, 0x0503, 0x0807, 0x0804, 0x0805, 0x0806, 0x0401, 0x0501, 0x0601, 0 };

struct tls *tls_new(struct tls_io *io, struct tls_ca *ca, const char *host, int verify)
{
    struct tls *t = malloc(sizeof *t);
    if (!t) return 0;
    memset(t, 0, sizeof *t);
    tls_setup();
    t->io = *io;
    t->ca = ca;
    t->verify = verify;
    strncpy(t->host, host ? host : "", sizeof t->host - 1);
    sha256_init(&t->th);
    sha384_init(&t->th384);
    t->hash = -1;                               /* both until the ServerHello */
    return t;
}

void tls_offer(struct tls *t, int suite) { t->offer = suite; }
struct tls_err *tls_error(struct tls *t) { return &t->err; }

const char *tls_suite(struct tls *t)
{
    return t->suite == 0x1303 ? "TLS_CHACHA20_POLY1305_SHA256" : t->suite == 0x1301 ? "TLS_AES_128_GCM_SHA256" :
           t->suite == 0x1302 ? "TLS_AES_256_GCM_SHA384" : "";
}

/* the transcript: into both hashes until the suite picks one */
static void add(struct tls *t, const unsigned char *m, long n)
{
    if (t->hash < 0 || t->hash == tls_sha256) sha256_process(&t->th, m, n);
    if (t->hash < 0) sha384_process(&t->th384, m, n);
    else if (t->hash != tls_sha256) sha384_process(&t->th, m, n);
}

/* the next handshake message (type, body, length): reads records as
 * needed. The message stays at the start of t->hs until drop(). */
static int next_msg(struct tls *t, int *type, unsigned char **body, long *len)
{
    for (;;) {
        if (t->hslen >= 4 && t->hslen >= 4 + tls_get24(t->hs + 1)) {
            *type = t->hs[0];
            *len = tls_get24(t->hs + 1);
            *body = t->hs + 4;
            return 0;
        }
        int r = tls_rec_read(t);
        if (r == 0) return tls_fail(t, TLS_EEOF, -1, "UNEXPECTED_EOF_WHILE_READING", "EOF occurred in violation of protocol");
        if (r < 0) return -1;
        if (t->ptype != 22) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "unexpected message");
        if (t->hslen + t->plen > 65536 + 4) return tls_fail(t, TLS_EPROTO, 50, "EXCESSIVE_MESSAGE_SIZE", "a handshake message too long");
        if (t->hslen + t->plen > t->hscap) {
            long cap = t->hscap ? t->hscap * 2 : 8192;
            unsigned char *b;
            while (cap < t->hslen + t->plen) cap *= 2;
            b = malloc(cap);
            if (!b) return tls_fail(t, TLS_EPROTO, 80, "MALLOC_FAILURE", "out of memory");
            if (t->hslen) memcpy(b, t->hs, t->hslen);
            free(t->hs);
            t->hs = b;
            t->hscap = cap;
        }
        memcpy(t->hs + t->hslen, t->plain, t->plen);
        t->hslen += t->plen;
        t->ppos = t->plen;
    }
}

/* the message at the start of t->hs is done: into the transcript (add)
 * and out of the buffer */
static void drop(struct tls *t, int addit)
{
    long n = 4 + tls_get24(t->hs + 1);
    if (addit) add(t, t->hs, n);
    memmove(t->hs, t->hs + n, t->hslen - n);
    t->hslen -= n;
}

static int client_hello(struct tls *t)
{
    static const unsigned char base[32] = { 9 };
    unsigned char m[600], *x, ip[4];
    long n, e, i;
    tls_random(t->random, 32);
    tls_random(t->sid, 32);
    tls_random(t->priv, 32);
    dropbear_curve25519_scalarmult(t->pub, t->priv, base);
    m[0] = 1;
    m[4] = 3;
    m[5] = 3;
    memcpy(m + 6, t->random, 32);
    m[38] = 32;
    memcpy(m + 39, t->sid, 32);
    n = 71;
    tls_put16(m + n, t->offer ? 2 : 6);
    n += 2;
    /* ChaCha20-Poly1305 first (this code's faster one), then AES-128-GCM
     * and AES-256-GCM; the AES ones first when the machine's crypto
     * engine does them. A server that keeps its own order takes what
     * it likes best of the three. */
    static const int soft[3] = { 0x1303, 0x1301, 0x1302 }, hard[3] = { 0x1301, 0x1302, 0x1303 };
    const int *order = !t->offer && tls_hw_aes() ? hard : soft;
    for (int i = 0; i < 3; i++)
        if (!t->offer || t->offer == order[i]) { m[n] = 0x13; m[n + 1] = (unsigned char)order[i]; n += 2; }
    m[n++] = 1;
    m[n++] = 0;
    e = n;
    n += 2;
    x = m + n;
    if (*t->host && !tls_is_ip(t->host, ip) && strlen(t->host) < 256) {    /* server_name */
        long hl = strlen(t->host);
        tls_put16(x, 0);
        tls_put16(x + 2, hl + 5);
        tls_put16(x + 4, hl + 3);
        x[6] = 0;
        tls_put16(x + 7, hl);
        memcpy(x + 9, t->host, hl);
        x += 9 + hl;
    }
    tls_put16(x, 10);                           /* supported_groups: x25519 */
    tls_put16(x + 2, 4);
    tls_put16(x + 4, 2);
    tls_put16(x + 6, 0x1d);
    x += 8;
    tls_put16(x, 13);                           /* signature_algorithms */
    for (i = 0; schemes[i]; i++) tls_put16(x + 6 + 2 * i, schemes[i]);
    tls_put16(x + 2, 2 * i + 2);
    tls_put16(x + 4, 2 * i);
    x += 6 + 2 * i;
    tls_put16(x, 43);                           /* supported_versions: TLS 1.3 */
    tls_put16(x + 2, 3);
    x[4] = 2;
    tls_put16(x + 5, 0x0304);
    x += 7;
    tls_put16(x, 51);                           /* key_share */
    tls_put16(x + 2, 38);
    tls_put16(x + 4, 36);
    tls_put16(x + 6, 0x1d);
    tls_put16(x + 8, 32);
    memcpy(x + 10, t->pub, 32);
    x += 42;
    n = x - m;
    tls_put16(m + e, n - e - 2);
    tls_put24(m + 1, n - 4);
    add(t, m, n);
    return tls_rec_write(t, 22, m, n);
}

static int bad(struct tls *t, const char *what) { return tls_fail(t, TLS_EPROTO, 50, "DECODE_ERROR", what); }

static int server_hello(struct tls *t, unsigned char *b, long n)
{
    unsigned char shared[32], early[48], derived[48], zero[48];
    long p, end, i, version = 0, keyok = 0, z = 0;
    if (n < 38 + 1) return bad(t, "a short ServerHello");
    if (!memcmp(b + 2, hrr_random, 32))
        return tls_fail(t, TLS_EPROTO, 40, "HANDSHAKE_FAILURE", "the server asks for another key share (HelloRetryRequest); this client has X25519 only");
    p = 34;
    if (b[p] != 32 || memcmp(b + p + 1, t->sid, 32)) return tls_fail(t, TLS_EPROTO, 47, "ILLEGAL_PARAMETER", "the session id is not echoed");
    p += 33;
    if (p + 5 > n) return bad(t, "a short ServerHello");
    t->suite = (int)tls_get16(b + p);
    if ((t->suite != 0x1303 && t->suite != 0x1301 && t->suite != 0x1302) || (t->offer && t->suite != t->offer) || b[p + 2])
        return tls_fail(t, TLS_EPROTO, 47, "WRONG_CIPHER_RETURNED", "the server chose a cipher suite not offered");
    t->keylen = t->suite == 0x1301 ? 16 : 32;
    if (t->suite == 0x1302) {                   /* SHA-384: its transcript from here on */
        t->th = t->th384;
        t->hash = tls_sha384;
        t->hlen = 48;
    } else {
        t->hash = tls_sha256;
        t->hlen = 32;
    }
    end = p + 5 + tls_get16(b + p + 3);
    if (end > n) return bad(t, "a bad ServerHello");
    for (p += 5; p + 4 <= end; p += 4 + tls_get16(b + p + 2)) {
        long et = tls_get16(b + p), el = tls_get16(b + p + 2);
        if (p + 4 + el > end) return bad(t, "a bad extension");
        if (et == 43 && el == 2) version = tls_get16(b + p + 4);
        if (et == 51) {
            if (el != 36 || tls_get16(b + p + 4) != 0x1d || tls_get16(b + p + 6) != 32)
                return tls_fail(t, TLS_EPROTO, 47, "BAD_KEY_SHARE", "the server's key share is not X25519");
            dropbear_curve25519_scalarmult(shared, t->priv, b + p + 8);
            keyok = 1;
        }
    }
    if (version != 0x0304)
        return tls_fail(t, TLS_EPROTO, 70, "UNSUPPORTED_PROTOCOL", "the server does not speak TLS 1.3");
    if (!keyok) return tls_fail(t, TLS_EPROTO, 109, "MISSING_KEY_SHARE", "no key share");
    for (i = 0; i < 32; i++) z += shared[i];
    if (!z) return tls_fail(t, TLS_EPROTO, 47, "BAD_KEY_SHARE", "a degenerate X25519 key");
    memset(zero, 0, sizeof zero);
    tls_hkdf_extract(t->hash, zero, zero, t->hlen, early);
    tls_derive(t->hash, early, "derived", 0, derived);
    tls_hkdf_extract(t->hash, derived, shared, 32, t->hsecret);
    drop(t, 1);
    tls_derive(t->hash, t->hsecret, "c hs traffic", &t->th, t->csecret);
    tls_derive(t->hash, t->hsecret, "s hs traffic", &t->th, t->ssecret);
    tls_set_key(t, &t->rk, t->ssecret);
    return 0;
}

/* the Certificate message: the chain, then its check */
static int certificate(struct tls *t, unsigned char *b, long n)
{
    long p, end;
    t->certmsg = malloc(n);
    if (!t->certmsg) return tls_fail(t, TLS_EPROTO, 80, "MALLOC_FAILURE", "out of memory");
    memcpy(t->certmsg, b, n);
    b = t->certmsg;
    if (n < 4 || 1 + b[0] + 3 > n) return bad(t, "a bad Certificate");
    p = 1 + b[0];
    end = p + 3 + tls_get24(b + p);
    if (end != n) return bad(t, "a bad Certificate");
    for (p += 3; p + 3 <= end && t->nchain < 10;) {
        long cl = tls_get24(b + p);
        if (p + 3 + cl + 2 > end) return bad(t, "a bad Certificate");
        if (x509_parse(&t->chain[t->nchain], b + p + 3, cl)) return tls_fail(t, TLS_EPROTO, 42, "BAD_CERTIFICATE", "a certificate that cannot be parsed");
        t->nchain++;
        p += 3 + cl;
        p += 2 + tls_get16(b + p);
    }
    if (!t->nchain) return tls_fail(t, TLS_EPROTO, 50, "PEER_DID_NOT_RETURN_A_CERTIFICATE", "no certificate");
    if (t->verify && tls_verify_chain(t)) return -1;
    return 0;
}

static int cert_verify(struct tls *t, unsigned char *b, long n)
{
    static const char *ctx = "TLS 1.3, server CertificateVerify";
    unsigned char m[64 + 34 + 48];
    long sl;
    if (n < 4 || 4 + (sl = tls_get16(b + 2)) != n) return bad(t, "a bad CertificateVerify");
    memset(m, 0x20, 64);
    memcpy(m + 64, ctx, 33);
    m[97] = 0;
    tls_hash_now(t->hash, &t->th, m + 98);
    if (!sig_verify(&t->chain[0], 0, (int)tls_get16(b), m, 98 + t->hlen, b + 4, sl))
        return tls_fail(t, TLS_EPROTO, 51, "BAD_SIGNATURE", "the server's CertificateVerify signature does not verify");
    return 0;
}

/* HMAC(finished key of secret, the transcript so far) */
static void finished(struct tls *t, const unsigned char *secret, unsigned char *out)
{
    unsigned char fk[48], h[48];
    unsigned long n = (unsigned long)t->hlen;
    tls_expand_label(t->hash, secret, "finished", 0, 0, fk, t->hlen);
    tls_hash_now(t->hash, &t->th, h);
    hmac_memory(t->hash, fk, (unsigned long)t->hlen, h, (unsigned long)t->hlen, out, &n);
}

int tls_handshake(struct tls *t)
{
    unsigned char *b, fin[4 + 48], zero[48], derived[48], cap[48], sap[48];
    static const unsigned char ccs[1] = { 1 };
    long n;
    int type, want = 8, certreq = 0;
    if (t->state == 1) return 0;
    if (t->state != 0) return -1;
    if (client_hello(t) || next_msg(t, &type, &b, &n)) return -1;
    if (type != 2) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "unexpected message");
    if (server_hello(t, b, n)) return -1;
    for (;;) {
        if (next_msg(t, &type, &b, &n)) return -1;
        if (type == 13 && want == 11) { certreq = 1; drop(t, 1); continue; }
        if (type != want) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "unexpected message");
        if (type == 8) want = 11;
        else if (type == 11) { if (certificate(t, b, n)) return -1; want = 15; }
        else if (type == 15) { if (cert_verify(t, b, n)) return -1; want = 20; }
        else {
            finished(t, t->ssecret, fin);
            if (n != t->hlen || mem_neq(fin, b, t->hlen))
                return tls_fail(t, TLS_EPROTO, 51, "DIGEST_CHECK_FAILED", "the server's Finished does not verify");
            drop(t, 1);
            break;
        }
        drop(t, 1);
    }
    memset(zero, 0, sizeof zero);
    tls_derive(t->hash, t->hsecret, "derived", 0, derived);
    tls_hkdf_extract(t->hash, derived, zero, t->hlen, t->master);
    tls_derive(t->hash, t->master, "c ap traffic", &t->th, cap);
    tls_derive(t->hash, t->master, "s ap traffic", &t->th, sap);
    if (tls_rec_write(t, 20, ccs, 1)) return -1;
    tls_set_key(t, &t->wk, t->csecret);
    if (certreq) {                              /* no client certificate */
        unsigned char c[8] = { 11, 0, 0, 4, 0, 0, 0, 0 };
        add(t, c, 8);
        if (tls_rec_write(t, 22, c, 8)) return -1;
    }
    fin[0] = 20;
    tls_put24(fin + 1, t->hlen);
    finished(t, t->csecret, fin + 4);
    add(t, fin, 4 + t->hlen);
    if (tls_rec_write(t, 22, fin, 4 + t->hlen)) return -1;
    tls_set_key(t, &t->rk, sap);
    tls_set_key(t, &t->wk, cap);
    t->state = 1;
    return 0;
}

/* messages after the handshake: tickets are ignored, KeyUpdate obeyed */
static int post_handshake(struct tls *t)
{
    unsigned char *b, nk[48];
    long n;
    int type;
    while (t->hslen >= 4 && t->hslen >= 4 + tls_get24(t->hs + 1)) {
        next_msg(t, &type, &b, &n);
        if (type == 24) {
            int request = n == 1 && b[0] == 1;
            tls_expand_label(t->hash, t->rk.secret, "traffic upd", 0, 0, nk, t->hlen);
            tls_set_key(t, &t->rk, nk);
            if (request) {
                unsigned char m[5] = { 24, 0, 0, 1, 0 };
                if (tls_rec_write(t, 22, m, 5)) return -1;
                tls_expand_label(t->hash, t->wk.secret, "traffic upd", 0, 0, nk, t->hlen);
                tls_set_key(t, &t->wk, nk);
            }
        } else if (type != 4) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "unexpected message");
        drop(t, 0);
    }
    return 0;
}

long tls_read(struct tls *t, unsigned char *buf, long n)
{
    if (t->state == 2) return 0;
    if (t->state != 1) return -1;
    while (t->ppos >= t->plen || t->ptype != 23) {
        int r = tls_rec_read(t);
        if (r == 0) { t->state = 2; return 0; }
        if (r < 0) return -1;
        if (t->ptype == 22) {
            if (t->hslen + t->plen > 65536 || !t->hs) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "a handshake message too long");
            if (t->hslen + t->plen > t->hscap) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "a handshake message too long");
            memcpy(t->hs + t->hslen, t->plain, t->plen);
            t->hslen += t->plen;
            t->ppos = t->plen;
            if (post_handshake(t)) return -1;
        }
    }
    if (n > t->plen - t->ppos) n = t->plen - t->ppos;
    memcpy(buf, t->plain + t->ppos, n);
    t->ppos += n;
    return n;
}

long tls_write(struct tls *t, const unsigned char *buf, long n)
{
    if (t->state != 1) return tls_fail(t, TLS_ECLOSED, -1, "PROTOCOL_IS_SHUTDOWN", "the connection is closed");
    if (tls_rec_write(t, 23, buf, n)) return -1;
    return n;
}

void tls_close(struct tls *t)
{
    if (t->state == 1) {
        t->state = 2;
        tls_alert(t, 0);
    }
}

void tls_free(struct tls *t)
{
    if (!t) return;
    free(t->hs);
    free(t->certmsg);
    free(t);
}
