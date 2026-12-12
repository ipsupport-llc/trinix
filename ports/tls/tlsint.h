/* tlsint.h - the inside of the TLS client (tls.h): records and keys
 * (record.c), the handshake (handshake.c), X.509 (x509.c), certificate
 * checks (verify.c), GCM (gcm.c). */
#ifndef TLSINT_H
#define TLSINT_H
#include "tomcrypt.h"
#include "tls.h"
#include <stdlib.h>
#include <string.h>

#define TLS_MAXPLAIN 16384
#define TLS_MAXREC (TLS_MAXPLAIN + 256)

/* GCM: the hash key H's multiples (gcm.c). On the binary machines a
 * state is four 32-bit words; on trivm the same 128 bits are eight
 * 16-bit chunks kept as trits (gcm.c), so y is GHASH_WORDS longs and
 * is made the zero state with ghash_zero, not by writing zeros. */
#ifdef __trivm__
#define GHASH_WORDS 8
#else
#define GHASH_WORDS 4
#endif
struct ghash {
    long h[16][GHASH_WORDS];
#if defined(__x86_64__) && defined(__trinix__)
    unsigned char hr[16];       /* H bit-reversed a byte, for PCLMULQDQ (gcm.c) */
#endif
};
void ghash_zero(long *y);
int tls_hw_aes(void);           /* record.c: /dev/crypto does AES-GCM (crypto(4)) */
void ghash_init(struct ghash *g, const unsigned char *h);
void ghash_add(struct ghash *g, long *y, const unsigned char *p, long n);   /* y: GHASH_WORDS words */
void ghash_tag(struct ghash *g, long *y, long alen, long clen, const unsigned char *ej0, unsigned char *tag);

/* one direction's traffic keys */
struct tls_key {
    int on;
    unsigned char key[32], iv[12], secret[48];
    int keylen;
    long seq;
    symmetric_key aes;          /* AES-128-GCM, AES-256-GCM */
    struct ghash gcm;
};

/* a parsed certificate (x509.c); pointers into der */
enum { K_NONE, K_RSA, K_P256, K_P384, K_ED25519 };
enum { S_NONE, S_RSA_SHA1, S_RSA_SHA256, S_RSA_SHA384, S_RSA_SHA512, S_ECDSA_SHA256,
       S_ECDSA_SHA384, S_ECDSA_SHA512, S_ED25519 };
struct x509 {
    const unsigned char *der, *tbs, *sig, *issuer, *subject, *key, *san;
    long derlen, tbslen, siglen, issuerlen, subjectlen, keylen, sanlen;
    int sigalg, keytype;
    long notbefore, notafter;   /* seconds since 1970, UTC */
    int ca, pathlen;            /* basicConstraints; pathlen -1: none */
    int keyusage;               /* bits as in the DER BIT STRING, -1: absent */
    int eku;                    /* extendedKeyUsage: -1 absent, 1 serverAuth or any, 0 neither */
    int critical;               /* an unknown critical extension */
    const unsigned char *ski, *aki;     /* subject / authority key identifiers, or 0 */
    long skilen, akilen;
};
int x509_parse(struct x509 *c, const unsigned char *der, long n);   /* 0, -1 */
int x509_name_eq(const unsigned char *a, long alen, const unsigned char *b, long blen);
long x509_time_now(void);

/* signatures (verify.c): alg is S_* for certificates, the TLS
 * SignatureScheme (0x0804 ...) when scheme is set */
int sig_verify(struct x509 *key, int alg, int scheme, const unsigned char *msg, long mlen,
               const unsigned char *sig, long slen);

struct tls_ca {
    long n, cap;
    struct x509 *c;
};

struct tls {
    struct tls_io io;
    struct tls_ca *ca;
    char host[256];
    int verify, offer, suite, keylen;
    int state;                  /* 0 new, 1 connected, 2 closed, 3 failed */
    struct tls_err err;
    /* records in: the raw record, then its plaintext */
    unsigned char in[5 + TLS_MAXREC];
    long inlen;
    unsigned char *plain;
    long ppos, plen;
    int ptype;
    /* handshake messages in: whole messages are taken from here */
    unsigned char *hs;
    long hslen, hscap;
    struct tls_key rk, wk;
    hash_state th, th384;       /* the transcript hash: SHA-256 and SHA-384 until the suite says which */
    int hash, hlen;             /* the suite's hash (a libtomcrypt index) and its length, 32 or 48 */
    unsigned char priv[32], pub[32], random[32], sid[32];
    unsigned char hsecret[48], csecret[48], ssecret[48], master[48];
    unsigned char out[5 + TLS_MAXREC];
    /* the server's certificates */
    unsigned char *certmsg;
    struct x509 chain[10];
    int nchain;
};

/* record.c */
extern int tls_sha256, tls_sha384;
void tls_setup(void);
int tls_fail(struct tls *t, int kind, int alert, const char *reason, const char *msg);
int tls_rec_read(struct tls *t);        /* 1 a record in plain/plen, 0 the end, -1 */
int tls_rec_write(struct tls *t, int type, const unsigned char *p, long n);
void tls_alert(struct tls *t, int desc);
/* the key schedule on hash h (tls_sha256, tls_sha384): secrets are its length */
void tls_hkdf_extract(int h, const unsigned char *salt, const unsigned char *ikm, long ikmlen, unsigned char *out);
void tls_expand_label(int h, const unsigned char *secret, const char *label, const unsigned char *ctx, long ctxlen,
                      unsigned char *out, long n);
void tls_derive(int h, const unsigned char *secret, const char *label, hash_state *th, unsigned char *out);
void tls_set_key(struct tls *t, struct tls_key *k, const unsigned char *secret);
void tls_hash_now(int h, hash_state *th, unsigned char *out);
void tls_put16(unsigned char *p, long v);
void tls_put24(unsigned char *p, long v);
long tls_get16(const unsigned char *p);
long tls_get24(const unsigned char *p);

/* verify.c: the server's chain against t->ca and t->host */
int tls_verify_chain(struct tls *t);
int tls_is_ip(const char *host, unsigned char *ip);

#endif
