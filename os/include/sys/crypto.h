/* sys/crypto.h - /dev/crypto (crypto(4)): a machine's crypto engine.
 * Shared by the kernel and userland (the TLS port). Open to every user;
 * where there is no engine the node is not there and programs use
 * their own code. */
#ifndef _SYS_CRYPTO_H
#define _SYS_CRYPTO_H

/* one AES operation, done whole while the call lasts */
struct crypto_aes {
    long op;                    /* CRYPTO_ENCRYPT or CRYPTO_DECRYPT */
    long mode;                  /* CRYPTO_ECB, _CBC, _CTR, _GCM */
    long keylen;                /* 16, 24 or 32 bytes */
    long key;                   /* the key */
    long iv;                    /* CBC, CTR: 16 bytes in, the next ones out (to go on
                                   with the stream); GCM: the 12-byte nonce; ECB: 0 */
    long aad, aadlen;           /* GCM: additional data, CRYPTO_AAD_MAX bytes at most */
    long src, dst, len;         /* CRYPTO_MAX bytes at most; ECB and CBC whole blocks.
                                   CTR and GCM any length (a CTR stream that ends inside
                                   a block goes on at the next block) */
    long tag;                   /* GCM: 16 bytes, out when encrypting, in when decrypting */
    long verified;              /* GCM decrypting, out: 1 the tag matched and dst has the
                                   text, 0 it did not and dst is untouched */
};

/* a hash on the engine, in steps: CRYPTO_HASH_INIT (alg), then
 * CRYPTO_HASH_UPDATE (data, len) as often as needed, then
 * CRYPTO_HASH_FINAL (out: outlen bytes, the digest's length). One hash
 * at a time on the engine, held by the open file that started it until
 * its FINAL or its close; INIT finds it taken (EBUSY) while another
 * file's hash is in use, and takes it over from one idle for a second,
 * whose next step then fails with EIO. A program gets EBUSY or EIO back
 * and hashes on its own. */
struct crypto_hash {
    long op;                    /* CRYPTO_HASH_INIT, _UPDATE, _FINAL */
    long alg;                   /* INIT: CRYPTO_SHA224, _SHA256, _SHA384, _SHA512 */
    long data, len;             /* UPDATE: CRYPTO_MAX bytes at most */
    long out, outlen;           /* FINAL: the digest; outlen out */
};

#define CRYPTO_AES 0x7401
#define CRYPTO_HASH 0x7402
#define CRYPTO_HASH_INIT 1
#define CRYPTO_HASH_UPDATE 2
#define CRYPTO_HASH_FINAL 3
#define CRYPTO_SHA224 3
#define CRYPTO_SHA256 4
#define CRYPTO_SHA384 5
#define CRYPTO_SHA512 6
#define CRYPTO_ENCRYPT 0
#define CRYPTO_DECRYPT 1
#define CRYPTO_ECB 0
#define CRYPTO_CBC 1
#define CRYPTO_CTR 4
#define CRYPTO_GCM 6
#define CRYPTO_MAX 65536
#define CRYPTO_AAD_MAX 4096

#endif
