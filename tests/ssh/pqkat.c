/* Deterministic test randomness is linked only into this executable. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mlkem768.h"
#include "sntrup761.h"

static uint32_t state;
volatile int16_t crypto_int16_optblocker = 0;
volatile int32_t crypto_int32_optblocker = 0;
volatile int64_t crypto_int64_optblocker = 0;

void genrandom(unsigned char *buf, unsigned int len)
{
    for (unsigned int i = 0; i < len; ++i) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        buf[i] = (uint8_t)state;
    }
}

void dropbear_exit(const char *message, ...)
{
    fprintf(stderr, "%s\n", message);
    exit(1);
}

void m_burn(void *data, unsigned int len)
{
    volatile unsigned char *buf = data;
    while (len-- > 0)
        *buf++ = 0;
}

#if !defined(__trinix__) && !defined(HAVE_DECL_HTOLE64)
/* The host build uses Dropbear's bundled SHA-512 and needs the same
 * endian conversions as its ordinary compat.c supplies. */
uint64_t htole64(uint64_t v)
{
    uint64_t le;
    unsigned char *bytes = (unsigned char *)&le;
    for (int i = 0; i < 8; ++i)
        bytes[i] = (uint8_t)(v >> (8 * i));
    return le;
}

uint64_t le64toh(uint64_t v)
{
    return htole64(v);
}

uint32_t le32toh(uint32_t v)
{
    const unsigned char *bytes = (const unsigned char *)&v;
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}
#endif

struct kem {
    const char *name;
    size_t pk_len, sk_len, ct_len, key_len;
    int (*keypair)(unsigned char *, unsigned char *);
    int (*enc)(unsigned char *, unsigned char *, const unsigned char *);
    int (*dec)(unsigned char *, const unsigned char *, const unsigned char *);
};

#define KEM(name) { #name, crypto_kem_##name##_PUBLICKEYBYTES, \
    crypto_kem_##name##_SECRETKEYBYTES, crypto_kem_##name##_CIPHERTEXTBYTES, \
    crypto_kem_##name##_BYTES, crypto_kem_##name##_keypair, \
    crypto_kem_##name##_enc, crypto_kem_##name##_dec }

static long elapsed_ms(struct timespec start, struct timespec end)
{
    return (end.tv_sec - start.tv_sec) * 1000L +
           (end.tv_nsec - start.tv_nsec) / 1000000L;
}

static int run(FILE *out, const struct kem *kem)
{
    unsigned char pk[2400], sk[2400], ct[1184], key[32], dec[32], rejected[32];
    struct timespec start, generated, encapsulated, finished;

    state = 0xc5a11ab1U;
    clock_gettime(CLOCK_MONOTONIC, &start);
    if (kem->keypair(pk, sk)) return 1;
    clock_gettime(CLOCK_MONOTONIC, &generated);
    if (kem->enc(ct, key, pk)) return 1;
    clock_gettime(CLOCK_MONOTONIC, &encapsulated);
    if (kem->dec(dec, ct, sk)) return 1;
    clock_gettime(CLOCK_MONOTONIC, &finished);
    printf("%s keypair %ld ms, encapsulation %ld ms, decapsulation %ld ms\n",
           kem->name, elapsed_ms(start, generated), elapsed_ms(generated, encapsulated),
           elapsed_ms(encapsulated, finished));
    fflush(stdout);

    if (fwrite(pk, 1, kem->pk_len, out) != kem->pk_len ||
        fwrite(sk, 1, kem->sk_len, out) != kem->sk_len ||
        fwrite(ct, 1, kem->ct_len, out) != kem->ct_len ||
        fwrite(key, 1, kem->key_len, out) != kem->key_len ||
        fwrite(dec, 1, kem->key_len, out) != kem->key_len)
        return 1;

    ct[kem->ct_len - 1] ^= 1;
    if (kem->dec(rejected, ct, sk) ||
        fwrite(rejected, 1, kem->key_len, out) != kem->key_len)
        return 1;
    if (memcmp(key, dec, kem->key_len) || memcmp(key, rejected, kem->key_len) == 0) {
        fprintf(stderr, "%s shared secret mismatch\n", kem->name);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const struct kem mlkem = KEM(mlkem768), sntrup = KEM(sntrup761);
    if (argc != 3) return 1;
    const struct kem *kem = strcmp(argv[1], "mlkem768") == 0 ? &mlkem : &sntrup;
    FILE *out = fopen(argv[2], "wb");
    if (!out) return 1;
    int rc = run(out, kem);
    return fclose(out) != 0 || rc;
}
