/* record.c - TLS 1.3 records (RFC 8446 5): reading and writing them,
 * their protection with ChaCha20-Poly1305 (RFC 8439) or AES-128-GCM,
 * alerts, and the key schedule's HKDF (RFC 5869) on SHA-256. */
#include "tlsint.h"
#ifdef __trivm__
#include "tomcrypt_trivm.h"                /* rijndael_trivm_ctr */
#endif

int tls_sha256 = -1;

void tls_setup(void)
{
    if (tls_sha256 >= 0) return;
    register_hash(&sha256_desc);
    register_hash(&sha384_desc);
    register_hash(&sha512_desc);
    register_cipher(&aes_desc);
    ltc_mp = ltm_desc;
    tls_sha256 = find_hash("sha256");
}

void tls_put16(unsigned char *p, long v) { p[0] = (unsigned char)(v / 256 % 256); p[1] = (unsigned char)(v % 256); }
void tls_put24(unsigned char *p, long v) { p[0] = (unsigned char)(v / 65536 % 256); tls_put16(p + 1, v); }
long tls_get16(const unsigned char *p) { return (long)p[0] * 256 + p[1]; }
long tls_get24(const unsigned char *p) { return (long)p[0] * 65536 + tls_get16(p + 1); }

/* OpenSSL's names for the alerts a server sends, as CPython shows them */
static const char *alert_name(int d)
{
    switch (d) {
    case 10: return "SSLV3_ALERT_UNEXPECTED_MESSAGE";
    case 20: return "SSLV3_ALERT_BAD_RECORD_MAC";
    case 40: return "SSLV3_ALERT_HANDSHAKE_FAILURE";
    case 42: return "SSLV3_ALERT_BAD_CERTIFICATE";
    case 47: return "SSLV3_ALERT_ILLEGAL_PARAMETER";
    case 48: return "TLSV1_ALERT_UNKNOWN_CA";
    case 50: return "TLSV1_ALERT_DECODE_ERROR";
    case 51: return "TLSV1_ALERT_DECRYPT_ERROR";
    case 70: return "TLSV1_ALERT_PROTOCOL_VERSION";
    case 80: return "TLSV1_ALERT_INTERNAL_ERROR";
    case 109: return "TLSV13_ALERT_MISSING_EXTENSION";
    case 112: return "TLSV1_UNRECOGNIZED_NAME";
    }
    return "TLSV1_ALERT_UNKNOWN";
}

/* record the error, send the alert (alert < 0: none) */
int tls_fail(struct tls *t, int kind, int alert, const char *reason, const char *msg)
{
    if (t->state == 3) return -1;
    t->state = 3;
    t->err.kind = kind;
    strncpy(t->err.reason, reason, sizeof t->err.reason - 1);
    strncpy(t->err.msg, msg, sizeof t->err.msg - 1);
    if (alert >= 0) tls_alert(t, alert);
    return -1;
}

void tls_alert(struct tls *t, int desc)
{
    unsigned char a[2];
    a[0] = desc ? 2 : 1;
    a[1] = (unsigned char)desc;
    tls_rec_write(t, 21, a, 2);
}

/* ---- HKDF on SHA-256 and the key schedule ---- */

void tls_hkdf_extract(const unsigned char *salt, const unsigned char *ikm, unsigned char *out)
{
    unsigned long n = 32;
    hmac_memory(tls_sha256, salt, 32, ikm, 32, out, &n);
}

/* HKDF-Expand-Label(secret, label, ctx, n) */
void tls_expand_label(const unsigned char *secret, const char *label, const unsigned char *ctx, long ctxlen,
                      unsigned char *out, long n)
{
    unsigned char info[100], t[32], c;
    long ln = strlen(label), k = 0, done = 0;
    tls_put16(info, n);
    info[2] = (unsigned char)(6 + ln);
    memcpy(info + 3, "tls13 ", 6);
    memcpy(info + 9, label, ln);
    info[9 + ln] = (unsigned char)ctxlen;
    if (ctxlen) memcpy(info + 10 + ln, ctx, ctxlen);
    for (c = 1; done < n; c++) {
        hmac_state h;
        unsigned long tl = 32;
        hmac_init(&h, tls_sha256, secret, 32);
        if (k) hmac_process(&h, t, 32);
        hmac_process(&h, info, 10 + ln + ctxlen);
        hmac_process(&h, &c, 1);
        hmac_done(&h, t, &tl);
        k = n - done < 32 ? n - done : 32;
        memcpy(out + done, t, k);
        done += k;
    }
}

void tls_hash_now(hash_state *th, unsigned char *out)
{
    hash_state c = *th;
    sha256_done(&c, out);
}

/* Derive-Secret(secret, label, transcript); th 0: the empty one */
void tls_derive(const unsigned char *secret, const char *label, hash_state *th, unsigned char *out)
{
    unsigned char h[32];
    if (th) tls_hash_now(th, h);
    else {
        hash_state e;
        sha256_init(&e);
        sha256_done(&e, h);
    }
    tls_expand_label(secret, label, h, 32, out, 32);
}

void tls_set_key(struct tls *t, struct tls_key *k, const unsigned char *secret)
{
    unsigned char zero[16], h[16];
    memcpy(k->secret, secret, 32);
    tls_expand_label(secret, "key", 0, 0, k->key, t->keylen);
    tls_expand_label(secret, "iv", 0, 0, k->iv, 12);
    k->seq = 0;
    k->on = 1;
    if (t->suite == 0x1301) {
        memset(zero, 0, 16);
        aes_setup(k->key, 16, 0, &k->aes);
        aes_ecb_encrypt(zero, h, &k->aes);
        ghash_init(&k->gcm, h);
    }
}

/* ---- AEAD ---- */

static void nonce(struct tls_key *k, unsigned char *n)
{
    long s = k->seq, i;
    memcpy(n, k->iv, 12);
    for (i = 11; i >= 4; i--) {
        n[i] = (unsigned char)(n[i] ^ (s % 256));
        s /= 256;
    }
}

static void le64(unsigned char *p, long v)
{
    int i;
    for (i = 0; i < 8; i++) { p[i] = (unsigned char)(v % 256); v /= 256; }
}

/* RFC 8439 2.8: p (n bytes) encrypted (enc) or decrypted in place; the
 * tag of the ciphertext */
static void chachapoly(struct tls_key *k, const unsigned char *nc, const unsigned char *aad, long alen,
                       unsigned char *p, long n, int enc, unsigned char *tag)
{
    chacha_state cs;
    poly1305_state ps;
    unsigned char block[64], pad[16], lens[16];
    unsigned long tl = 16;
    memset(pad, 0, 16);
    chacha_setup(&cs, k->key, 32, 20);
    chacha_ivctr32(&cs, nc, 12, 0);
    chacha_keystream(&cs, block, 64);           /* block 0: the Poly1305 key; data from block 1 */
    poly1305_init(&ps, block, 32);
    poly1305_process(&ps, aad, alen);
    if (alen % 16) poly1305_process(&ps, pad, 16 - alen % 16);
    if (enc) chacha_crypt(&cs, p, n, p);
    poly1305_process(&ps, p, n);
    if (n % 16) poly1305_process(&ps, pad, 16 - n % 16);
    le64(lens, alen);
    le64(lens + 8, n);
    poly1305_process(&ps, lens, 16);
    poly1305_done(&ps, tag, &tl);
    if (!enc) chacha_crypt(&cs, p, n, p);
}

/* NIST SP 800-38D with a 96-bit IV */
static void aesgcm(struct tls_key *k, const unsigned char *nc, const unsigned char *aad, long alen,
                   unsigned char *p, long n, int enc, unsigned char *tag)
{
    unsigned char j[16], ej0[16], ks[16];
    long y[GHASH_WORDS], off, i, m;
    memcpy(j, nc, 12);
    j[12] = j[13] = j[14] = 0;
    j[15] = 1;
    aes_ecb_encrypt(j, ej0, &k->aes);
    ghash_zero(y);
    ghash_add(&k->gcm, y, aad, alen);
    if (!enc) ghash_add(&k->gcm, y, p, n);
    for (off = 0; off < n; off += 16) {
        for (i = 15; i >= 12; i--) if (++j[i]) break;
        m = n - off < 16 ? n - off : 16;
#ifdef __trivm__
        if (m == 16) { rijndael_trivm_ctr(j, p + off, p + off, &k->aes); continue; }
#endif
        aes_ecb_encrypt(j, ks, &k->aes);
        for (i = 0; i < m; i++) p[off + i] = (unsigned char)(p[off + i] ^ ks[i]);
    }
    if (enc) ghash_add(&k->gcm, y, p, n);
    ghash_tag(&k->gcm, y, alen, n, ej0, tag);
}

static void seal(struct tls *t, struct tls_key *k, const unsigned char *aad, unsigned char *p, long n, int enc,
                 unsigned char *tag)
{
    unsigned char nc[12];
    nonce(k, nc);
    if (t->suite == 0x1303) chachapoly(k, nc, aad, 5, p, n, enc, tag);
    else aesgcm(k, nc, aad, 5, p, n, enc, tag);
    k->seq++;
}

/* ---- records ---- */

/* n bytes into t->in from t->inlen on; 1, 0 at the end before any byte
 * of a record, -1 */
static int fill(struct tls *t, long want)
{
    while (t->inlen < want) {
        long r = t->io.recv(t->io.arg, t->in + t->inlen, want - t->inlen);
        if (r == 0 && t->inlen == 0) return 0;
        if (r == 0) return tls_fail(t, TLS_EEOF, -1, "UNEXPECTED_EOF_WHILE_READING", "EOF occurred in violation of protocol");
        if (r < 0) return tls_fail(t, TLS_EIO, -1, "SYSCALL", "a read failed");
        t->inlen += r;
    }
    return 1;
}

int tls_rec_read(struct tls *t)
{
    for (;;) {
        unsigned char tag[16];
        long len, i;
        int r = fill(t, 5);
        if (r <= 0) return r;
        len = tls_get16(t->in + 3);
        if (len > TLS_MAXREC) return tls_fail(t, TLS_EPROTO, 22, "RECORD_OVERFLOW", "record overflow");
        if ((r = fill(t, 5 + len)) <= 0) return r < 0 ? r : tls_fail(t, TLS_EEOF, -1, "UNEXPECTED_EOF_WHILE_READING", "EOF occurred in violation of protocol");
        t->inlen = 0;
        t->ptype = t->in[0];
        t->plain = t->in + 5;
        t->ppos = 0;
        t->plen = len;
        if (t->ptype == 20) continue;           /* ChangeCipherSpec: middlebox compatibility */
        if (t->rk.on && t->ptype == 23) {
            if (len < 17) return tls_fail(t, TLS_EPROTO, 20, "DECRYPTION_FAILED_OR_BAD_RECORD_MAC", "bad record");
            seal(t, &t->rk, t->in, t->plain, len - 16, 0, tag);
            if (mem_neq(tag, t->plain + len - 16, 16))
                return tls_fail(t, TLS_EPROTO, 20, "DECRYPTION_FAILED_OR_BAD_RECORD_MAC", "decryption failed or bad record mac");
            for (i = len - 17; i >= 0 && !t->plain[i]; i--) ;
            if (i < 0) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "a record without a type");
            t->ptype = t->plain[i];
            t->plen = i;
        } else if (t->rk.on && t->ptype != 21)
            return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "an unprotected record");
        if (t->ptype == 21) {
            if (t->plen != 2) return tls_fail(t, TLS_EPROTO, 50, "DECODE_ERROR", "a bad alert");
            if (t->plain[1] == 0) { t->state = 2; return 0; }   /* close_notify */
            t->err.code = t->plain[1];
            return tls_fail(t, TLS_EALERT, -1, alert_name(t->plain[1]), "the server sent an alert");
        }
        if (t->ptype != 22 && t->ptype != 23) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "an unknown record type");
        if (!t->plen && t->ptype == 22) return tls_fail(t, TLS_EPROTO, 10, "UNEXPECTED_MESSAGE", "an empty handshake record");
        return 1;
    }
}

int tls_rec_write(struct tls *t, int type, const unsigned char *p, long n)
{
    do {
        long k = n > TLS_MAXPLAIN ? TLS_MAXPLAIN : n, len = k, off, r;
        unsigned char *o = t->out;
        o[0] = (unsigned char)(t->wk.on ? 23 : type);
        o[1] = 3;
        o[2] = (unsigned char)(t->wk.on || type != 22 ? 3 : 1);
        memcpy(o + 5, p, k);
        if (t->wk.on) {
            o[5 + k] = (unsigned char)type;
            len = k + 1 + 16;
            tls_put16(o + 3, len);
            seal(t, &t->wk, o, o + 5, k + 1, 1, o + 5 + k + 1);
        } else tls_put16(o + 3, len);
        for (off = 0; off < 5 + len; off += r) {
            r = t->io.send(t->io.arg, o + off, 5 + len - off);
            if (r <= 0) return tls_fail(t, TLS_EIO, -1, "SYSCALL", "a write failed");
        }
        p += k;
        n -= k;
    } while (n > 0);
    return 0;
}
