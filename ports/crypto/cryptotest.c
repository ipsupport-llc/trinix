/* cryptotest.c - known-answer tests, host cross-checks and benchmarks
 * for the crypto port (libtomcrypt, libtommath and dropbear's
 * curve25519.c as dropbear uses them).
 *
 *   cryptotest [kat]               every known-answer test
 *   cryptotest hash ALG FILE...    digest of each (byte) file, in hex
 *   cryptotest hmac ALG KEY FILE   HMAC with a hex key
 *   cryptotest aesctr KEY IV IN OUT   AES-CTR (big-endian counter)
 *   cryptotest chacha KEY NONCE CTR IN OUT   ChaCha20 (RFC 8439)
 *   cryptotest chacha64 KEY NONCE CTR IN OUT ChaCha20, 8-byte nonce (SSH)
 *   cryptotest x25519iter N        RFC 7748 5.2 iterated N times
 *   cryptotest poly1305 KEY FILE
 *   cryptotest bn FILE             lines "op a b [m]" in hex: mul, sqr,
 *                                  div (quotient remainder), exptmod,
 *                                  invmod, mulmod, nextprime, isprime
 *   cryptotest dh14 X              2^x mod the group14 prime
 *   cryptotest rsasign KEY FILE    KEY: lines n e d p q (hex); dropbear's
 *                                  blinded PKCS#1 v1.5 rsa-sha2-256
 *   cryptotest rsaverify KEY SIG FILE
 *   cryptotest x25519 K U
 *   cryptotest edkey               a fresh ed25519 key: sk pk
 *   cryptotest edsign SK PK FILE   cryptotest edverify PK SIG FILE
 *   cryptotest ecdh BITS PRIV PEERPUB    (ANSI X9.63 public key)
 *   cryptotest ecdsasign BITS PRIV FILE  cryptotest ecdsaverify BITS PUB R S FILE
 *   cryptotest random N            N bytes from genrandom()
 *   cryptotest hw [N]              /dev/crypto (crypto(4)) against this
 *                                  code: N random AES operations (200),
 *                                  then N/4 hashes in random pieces
 *   cryptotest hwbench MODE KB     /dev/crypto's AES-128 MODE (ctr gcm
 *                                  cbc ecb) or hash (sha256 sha512) over
 *                                  KB kilobytes, 16 KB a call
 *   cryptotest bench ALG N         N units of work, the user-mode
 *                                  instructions they took (thousands,
 *                                  trivm only) and their wall time;
 *                                  ALG bnOP@BITS benches one bignum op
 *                                  (mul sqr mulmod mont mod expt exptd
 *                                  fromubin toubin; bnOP@BITS#C sets
 *                                  the Karatsuba cutoffs to C digits
 *                                  for tuning)
 *
 * Hex arguments may also be given as @file. Byte files are files of
 * trytes 0..255 (tfs putb/getb).
 */
#include "tomcrypt.h"
#include "tommath.h"
#include "curve25519.h"
#include "dh_groups.h"
#include "ltc_prng.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/crypto.h>

void genrandom(unsigned char *buf, unsigned int len);
mp_err trinix_mp_rand_source(void *out, size_t size);

static int npass, nfail;
static int verbose = 1;

static void check(const char *name, int ok)
{
    if (ok) npass++; else nfail++;
    if (!ok || verbose) printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* hex (spaces ignored) to bytes; returns the length */
static unsigned long unhex(const char *s, unsigned char *out)
{
    unsigned long n = 0;
    int hi = -1;
    for (; *s; s++) {
        int v = hexval(*s);
        if (v < 0) continue;
        if (hi < 0) hi = v;
        else { out[n++] = (unsigned char)(hi * 16 + v); hi = -1; }
    }
    return n;
}

static void puthex(const unsigned char *b, unsigned long n)
{
    static const char d[] = "0123456789abcdef";
    char line[130];
    unsigned long i;
    int k = 0;
    for (i = 0; i < n; i++) {
        line[k++] = d[b[i] / 16];
        line[k++] = d[b[i] % 16];
        if (k == 128) { line[k] = 0; fputs(line, stdout); k = 0; }
    }
    line[k] = 0;
    fputs(line, stdout);
}

static int eqhex(const unsigned char *b, unsigned long n, const char *hex)
{
    static unsigned char want[1024];
    unsigned long m = unhex(hex, want);
    return m == n && memcmp(b, want, n) == 0;
}

/* a whole file (trytes 0..255 as bytes) */
static unsigned char *readfile(const char *path, unsigned long *len)
{
    long cap = 4096, n = 0, k;
    unsigned char *b = malloc(cap);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { fprintf(stderr, "cryptotest: cannot open %s\n", path); exit(2); }
    for (;;) {
        if (n == cap) { cap *= 2; b = realloc(b, cap); }
        k = read(fd, b + n, cap - n);
        if (k <= 0) break;
        n += k;
    }
    close(fd);
    *len = n;
    return b;
}

static void writefile(const char *path, const unsigned char *b, unsigned long n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, b, n) != (long)n) { fprintf(stderr, "cryptotest: cannot write %s\n", path); exit(2); }
    close(fd);
}

/* a hex argument, or @file holding hex */
static char *hexarg(const char *a)
{
    unsigned long n;
    char *s;
    if (a[0] != '@') return (char *)a;
    s = (char *)readfile(a + 1, &n);
    s = realloc(s, n + 1);
    s[n] = 0;
    return s;
}

static unsigned long hexbytes(const char *a, unsigned char *out)
{
    return unhex(hexarg(a), out);
}

/* ---------------- setup ---------------- */

static int idx_sha1, idx_sha256, idx_sha384, idx_sha512, idx_aes, idx_prng;

static void setup(void)
{
    register_hash(&sha1_desc);
    register_hash(&sha256_desc);
    register_hash(&sha384_desc);
    register_hash(&sha512_desc);
    register_cipher(&aes_desc);
    register_prng(&dropbear_prng_desc);
    idx_sha1 = find_hash("sha1");
    idx_sha256 = find_hash("sha256");
    idx_sha384 = find_hash("sha384");
    idx_sha512 = find_hash("sha512");
    idx_aes = find_cipher("aes");
    idx_prng = find_prng("dropbear_prng");
    ltc_mp = ltm_desc;
    mp_rand_source(trinix_mp_rand_source);
}

static int hashidx(const char *name)
{
    int i = find_hash(name);
    if (i < 0) { fprintf(stderr, "cryptotest: no hash %s\n", name); exit(2); }
    return i;
}

/* ---------------- known answers ---------------- */

static const char m448[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
static const char m896[] = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                           "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";

static void kat_hash(const char *name, int idx, const char *msg, const char *want)
{
    unsigned char out[64];
    unsigned long n = sizeof out;
    int err = hash_memory(idx, (const unsigned char *)msg, strlen(msg), out, &n);
    check(name, err == CRYPT_OK && eqhex(out, n, want));
}

/* FIPS 180-4 examples (NIST CSRC "Examples with intermediate values") */
static void kat_sha(void)
{
    kat_hash("sha1 abc", idx_sha1, "abc", "a9993e364706816aba3e25717850c26c9cd0d89d");
    kat_hash("sha1 448 bits", idx_sha1, m448, "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    kat_hash("sha256 empty", idx_sha256, "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    kat_hash("sha256 abc", idx_sha256, "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    kat_hash("sha256 448 bits", idx_sha256, m448, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    kat_hash("sha384 abc", idx_sha384, "abc", "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed"
             "8086072ba1e7cc2358baeca134c825a7");
    kat_hash("sha384 896 bits", idx_sha384, m896, "09330c33f71147e83d192fc782cd1b4753111b173b3b05d22fa08086e3b0f712"
             "fcc7c71a557e2db966c3e9fa91746039");
    kat_hash("sha512 abc", idx_sha512, "abc", "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
             "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    kat_hash("sha512 896 bits", idx_sha512, m896, "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
             "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909");
}

/* RFC 4231 test cases 1, 2, 3, 6, 7 (and RFC 2202 case 1 for SHA-1) */
static void kat_hmac(void)
{
    static const char *keys[] = {
        "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "4a656665",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 0, 0 };
    static const char *data[] = {
        "4869205468657265",
        "7768617420646f2079612077616e7420666f72206e6f7468696e673f",
        "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd",
        0, 0 };
    static const char *w256[] = {
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
        "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe",
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54",
        "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2" };
    static const char *w512[] = {
        "87aa7cdea5ef619d4ff0b4241a1d6cb02379f4e2ce4ec2787ad0b30545e17cde"
        "daa833b7d6b8a702038b274eaea3f4e4be9d914eeb61f1702e696c203a126854",
        "164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea250554"
        "9758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737",
        "fa73b0089d56a284efb0f0756c890be9b1b5dbdd8ee81a3655f83e33b2279d39"
        "bf3e848279a722c806b485a47e67c807b946a337bee8942674278859e13292fb",
        "80b24263c7c1a3ebb71493c1dd7be8b49b46d1f41b4aeec1121b013783f8f352"
        "6b56d037e05f2598bd0fd2215d6a1e5295e64f73f63f0aec8b915a985d786598",
        "e37b6a775dc87dbaa4dfa9f96e5e3ffddebd71f8867289865df5a32d20cdc944"
        "b6022cac3c4982b10d5eeb55c3e4de15134676fb6de0446065c97440fa8c6a58" };
    static const char *tc[] = { "1", "2", "3", "6", "7" };
    unsigned char key[131], msg[200], out[64];
    unsigned long kl, ml, n;
    char name[40];
    int i, err;
    for (i = 0; i < 5; i++) {
        if (keys[i]) kl = unhex(keys[i], key);
        else { memset(key, 0xaa, 131); kl = 131; }
        if (data[i]) ml = unhex(data[i], msg);
        else {
            strcpy((char *)msg, i == 3 ? "Test Using Larger Than Block-Size Key - Hash Key First"
                   : "This is a test using a larger than block-size key and a larger than block-size data."
                     " The key needs to be hashed before being used by the HMAC algorithm.");
            ml = strlen((char *)msg);
        }
        n = 32;
        err = hmac_memory(idx_sha256, key, kl, msg, ml, out, &n);
        sprintf(name, "hmac-sha256 rfc4231 %s", tc[i]);
        check(name, err == CRYPT_OK && eqhex(out, n, w256[i]));
        n = 64;
        err = hmac_memory(idx_sha512, key, kl, msg, ml, out, &n);
        sprintf(name, "hmac-sha512 rfc4231 %s", tc[i]);
        check(name, err == CRYPT_OK && eqhex(out, n, w512[i]));
    }
    kl = unhex(keys[0], key);
    n = 20;
    err = hmac_memory(idx_sha1, key, kl, (const unsigned char *)"Hi There", 8, out, &n);
    check("hmac-sha1 rfc2202 1", err == CRYPT_OK && eqhex(out, n, "b617318655057264e28bc0b6fb378c8ef146be00"));
}

/* FIPS 197 appendix C, SP 800-38A F.5.1 and F.5.5 */
static void kat_aes(void)
{
    static const char *pt = "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                            "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710";
    unsigned char key[32], in[64], out[64], iv[16];
    unsigned long kl, n;
    symmetric_key sk;
    symmetric_CTR ctr;
    int err;

    kl = unhex("000102030405060708090a0b0c0d0e0f", key);
    unhex("00112233445566778899aabbccddeeff", in);
    err = aes_setup(key, kl, 0, &sk);
    if (err == CRYPT_OK) err = aes_ecb_encrypt(in, out, &sk);
    check("aes-128 fips197 c.1", err == CRYPT_OK && eqhex(out, 16, "69c4e0d86a7b0430d8cdb78070b4c55a"));
    kl = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key);
    err = aes_setup(key, kl, 0, &sk);
    if (err == CRYPT_OK) err = aes_ecb_encrypt(in, out, &sk);
    check("aes-256 fips197 c.3", err == CRYPT_OK && eqhex(out, 16, "8ea2b7ca516745bfeafc49904b496089"));

    n = unhex(pt, in);
    unhex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff", iv);
    kl = unhex("2b7e151628aed2a6abf7158809cf4f3c", key);
    err = ctr_start(idx_aes, iv, key, kl, 0, CTR_COUNTER_BIG_ENDIAN, &ctr);
    if (err == CRYPT_OK) err = ctr_encrypt(in, out, n, &ctr);
    check("aes-128-ctr sp800-38a f.5.1", err == CRYPT_OK && eqhex(out, n,
          "874d6191b620e3261bef6864990db6ce9806f66b7970fdff8617187bb9fffdff"
          "5ae4df3edbd5d35e5b4f09020db03eab1e031dda2fbe03d1792170a0f3009cee"));
    ctr_done(&ctr);
    kl = unhex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4", key);
    err = ctr_start(idx_aes, iv, key, kl, 0, CTR_COUNTER_BIG_ENDIAN, &ctr);
    /* in pieces, as SSH packets arrive: 5 + 27 + 32 bytes */
    if (err == CRYPT_OK) err = ctr_encrypt(in, out, 5, &ctr);
    if (err == CRYPT_OK) err = ctr_encrypt(in + 5, out + 5, 27, &ctr);
    if (err == CRYPT_OK) err = ctr_encrypt(in + 32, out + 32, 32, &ctr);
    check("aes-256-ctr sp800-38a f.5.5", err == CRYPT_OK && eqhex(out, n,
          "601ec313775789a5b7a7f504bbf3d228f443e3ca4d62b59aca84e990cacaf5c5"
          "2b0930daa23de94ce87017ba2d84988ddfc9c58db67aada613c2dd08457941a6"));
    ctr_done(&ctr);
}

static const char sunscreen[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for "
                                "the future, sunscreen would be it.";

/* RFC 8439 ChaCha20-Poly1305 for IETF protocols */
static int poly_pad(poly1305_state *st, unsigned long n)
{
    static const unsigned char zero[16];
    return n % 16 ? poly1305_process(st, zero, 16 - n % 16) : CRYPT_OK;
}

static int aead_encrypt(const unsigned char *key, const unsigned char *nonce, const unsigned char *aad,
                        unsigned long aadlen, const unsigned char *in, unsigned long len,
                        unsigned char *out, unsigned char *tag)
{
    chacha_state cs;
    poly1305_state ps;
    unsigned char otk[64], lens[16];
    unsigned long tl = 16;
    int err, i;
    if ((err = chacha_setup(&cs, key, 32, 20)) != CRYPT_OK) return err;
    if ((err = chacha_ivctr32(&cs, nonce, 12, 0)) != CRYPT_OK) return err;
    if ((err = chacha_keystream(&cs, otk, 64)) != CRYPT_OK) return err;  /* block 0 */
    if ((err = chacha_crypt(&cs, in, len, out)) != CRYPT_OK) return err;  /* from block 1 */
    if ((err = poly1305_init(&ps, otk, 32)) != CRYPT_OK) return err;
    if ((err = poly1305_process(&ps, aad, aadlen)) != CRYPT_OK) return err;
    if ((err = poly_pad(&ps, aadlen)) != CRYPT_OK) return err;
    if ((err = poly1305_process(&ps, out, len)) != CRYPT_OK) return err;
    if ((err = poly_pad(&ps, len)) != CRYPT_OK) return err;
    for (i = 0; i < 8; i++) {
        lens[i] = (unsigned char)(aadlen >> (8 * i));
        lens[8 + i] = (unsigned char)(len >> (8 * i));
    }
    if ((err = poly1305_process(&ps, lens, 16)) != CRYPT_OK) return err;
    return poly1305_done(&ps, tag, &tl);
}

static void kat_chacha(void)
{
    unsigned char key[32], nonce[12], out[256], ks[64], tag[16], aad[12];
    unsigned long n = strlen(sunscreen), tl;
    chacha_state cs;
    int err, i;

    /* 2.3.2: the block function, as keystream at counter 1 */
    unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key);
    unhex("000000090000004a00000000", nonce);
    err = chacha_setup(&cs, key, 32, 20);
    if (err == CRYPT_OK) err = chacha_ivctr32(&cs, nonce, 12, 1);
    if (err == CRYPT_OK) err = chacha_keystream(&cs, ks, 64);
    check("chacha20 rfc8439 2.3.2", err == CRYPT_OK && eqhex(ks, 64,
          "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
          "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"));
    /* 2.4.2: encryption */
    unhex("000000000000004a00000000", nonce);
    err = chacha_setup(&cs, key, 32, 20);
    if (err == CRYPT_OK) err = chacha_ivctr32(&cs, nonce, 12, 1);
    if (err == CRYPT_OK) err = chacha_crypt(&cs, (const unsigned char *)sunscreen, n, out);
    check("chacha20 rfc8439 2.4.2", err == CRYPT_OK && eqhex(out, n,
          "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b"
          "f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
          "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
          "5af90bbf74a35be6b40b8eedf2785e42874d"));
    /* the 64-bit nonce form SSH uses (chacha20-poly1305@openssh.com):
     * key 0, nonce 0, counter 0 is RFC 8439 A.1 test vector 1 */
    memset(key, 0, 32);
    memset(nonce, 0, 12);
    err = chacha_setup(&cs, key, 32, 20);
    if (err == CRYPT_OK) err = chacha_ivctr64(&cs, nonce, 8, 0);
    if (err == CRYPT_OK) err = chacha_keystream(&cs, ks, 64);
    check("chacha20 ivctr64 rfc8439 a.1 #1", err == CRYPT_OK && eqhex(ks, 64,
          "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"
          "da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"));
    /* 2.5.2: Poly1305 */
    unhex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", key);
    tl = 16;
    err = poly1305_memory(key, 32, (const unsigned char *)"Cryptographic Forum Research Group", 34, tag, &tl);
    check("poly1305 rfc8439 2.5.2", err == CRYPT_OK && eqhex(tag, 16, "a8061dc1305136c6c22b8baf0c0127a9"));
    /* 2.6.2: Poly1305 key generation */
    unhex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key);
    unhex("000000000001020304050607", nonce);
    err = chacha_setup(&cs, key, 32, 20);
    if (err == CRYPT_OK) err = chacha_ivctr32(&cs, nonce, 12, 0);
    if (err == CRYPT_OK) err = chacha_keystream(&cs, ks, 32);
    check("poly1305 key gen rfc8439 2.6.2", err == CRYPT_OK && eqhex(ks, 32,
          "8ad5a08b905f81cc815040274ab29471a833b637e3fd0da508dbb8e2fdd1a646"));
    /* 2.8.2: the AEAD */
    unhex("070000004041424344454647", nonce);
    unhex("50515253c0c1c2c3c4c5c6c7", aad);
    err = aead_encrypt(key, nonce, aad, 12, (const unsigned char *)sunscreen, n, out, tag);
    check("chacha20-poly1305 aead rfc8439 2.8.2", err == CRYPT_OK && eqhex(out, n,
          "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
          "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
          "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
          "3ff4def08e4b7a9de576d26586cec64b6116") && eqhex(tag, 16, "1ae10b594f09e26a7e902ecbd0600691"));
    /* RFC 8439 A.3 vectors 4-11: the edge cases of the final reduction
     * (h >= p, s overflowing 2^128, carries out of the top limb) */
    {
        static const char *pv[][4] = {
        { "4", "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
          "2754776173206272696c6c69672c20616e642074686520736c6974687920746f7665730a446964206779726520616e642067696d626c6520696e2074686520776162653a0a416c6c206d696d737920776572652074686520626f726f676f7665732c0a416e6420746865206d6f6d65207261746873206f757467726162652e",
          "4541669a7eaaee61e708dc7cbcc5eb62" },
        { "5", "0200000000000000000000000000000000000000000000000000000000000000",
          "ffffffffffffffffffffffffffffffff",
          "03000000000000000000000000000000" },
        { "6", "02000000000000000000000000000000ffffffffffffffffffffffffffffffff",
          "02000000000000000000000000000000",
          "03000000000000000000000000000000" },
        { "7", "0100000000000000000000000000000000000000000000000000000000000000",
          "fffffffffffffffffffffffffffffffff0ffffffffffffffffffffffffffffff11000000000000000000000000000000",
          "05000000000000000000000000000000" },
        { "8", "0100000000000000000000000000000000000000000000000000000000000000",
          "fffffffffffffffffffffffffffffffffbfefefefefefefefefefefefefefefe01010101010101010101010101010101",
          "00000000000000000000000000000000" },
        { "9", "0200000000000000000000000000000000000000000000000000000000000000",
          "fdffffffffffffffffffffffffffffff",
          "faffffffffffffffffffffffffffffff" },
        { "10", "0100000000000000040000000000000000000000000000000000000000000000",
          "e33594d7505e43b900000000000000003394d7505e4379cd01000000000000000000000000000000000000000000000001000000000000000000000000000000",
          "14000000000000005500000000000000" },
        { "11", "0100000000000000040000000000000000000000000000000000000000000000",
          "e33594d7505e43b900000000000000003394d7505e4379cd010000000000000000000000000000000000000000000000",
          "13000000000000000000000000000000" },
        };
        unsigned char k[32], m[160];
        char name[48];
        unsigned long ml;
        int j;
        for (j = 0; j < (int)(sizeof pv / sizeof pv[0]); j++) {
            unhex(pv[j][1], k);
            ml = unhex(pv[j][2], m);
            tl = 16;
            err = poly1305_memory(k, 32, m, ml, tag, &tl);
            sprintf(name, "poly1305 rfc8439 a.3 #%s", pv[j][0]);
            check(name, err == CRYPT_OK && eqhex(tag, 16, pv[j][3]));
        }
    }
    /* Poly1305 in pieces of every length must equal the whole */
    for (i = 0; i < 256; i++) out[i] = (unsigned char)(i * 7 + 3);
    {
        unsigned char whole[16], parts[16];
        poly1305_state ps;
        int ok = 1, step;
        tl = 16;
        poly1305_memory(key, 32, out, 256, whole, &tl);
        for (step = 1; step <= 40; step += 3) {
            int pos = 0;
            poly1305_init(&ps, key, 32);
            while (pos < 256) {
                int k = 256 - pos < step ? 256 - pos : step;
                poly1305_process(&ps, out + pos, k);
                pos += k;
            }
            tl = 16;
            poly1305_done(&ps, parts, &tl);
            if (memcmp(whole, parts, 16)) ok = 0;
        }
        check("poly1305 split input", ok);
    }
}

/* RFC 7748 5.2, the iterated test: k = u = 9, then k, u = X25519(k, u), k */
static void x25519_iterate(long n, unsigned char *k)
{
    unsigned char u[32], r[32];
    long i;
    memset(k, 0, 32);
    memset(u, 0, 32);
    k[0] = u[0] = 9;
    for (i = 0; i < n; i++) {
        dropbear_curve25519_scalarmult(r, k, u);
        memcpy(u, k, 32);
        memcpy(k, r, 32);
    }
}

/* RFC 7748 5.2 and 6.1 */
static void kat_x25519(void)
{
    unsigned char k[32], u[32], out[32], pa[32], pb[32], sa[32], sb[32];
    static const unsigned char nine[32] = { 9 };
    unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", k);
    unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u);
    dropbear_curve25519_scalarmult(out, k, u);
    check("x25519 rfc7748 5.2 #1", eqhex(out, 32, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"));
    unhex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", k);
    unhex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493", u);
    dropbear_curve25519_scalarmult(out, k, u);
    check("x25519 rfc7748 5.2 #2", eqhex(out, 32, "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"));
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", k);
    dropbear_curve25519_scalarmult(pa, k, nine);
    memcpy(sa, k, 32);
    unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", k);
    dropbear_curve25519_scalarmult(pb, k, nine);
    memcpy(sb, k, 32);
    check("x25519 rfc7748 6.1 alice public", eqhex(pa, 32, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"));
    check("x25519 rfc7748 6.1 bob public", eqhex(pb, 32, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"));
    dropbear_curve25519_scalarmult(out, sa, pb);
    dropbear_curve25519_scalarmult(k, sb, pa);
    check("x25519 rfc7748 6.1 shared", eqhex(out, 32, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")
          && memcmp(out, k, 32) == 0);
    x25519_iterate(1, out);
    check("x25519 rfc7748 5.2 one iteration", eqhex(out, 32, "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079"));
}

/* RFC 8032 7.1 tests 1-3 */
static void kat_ed25519(void)
{
    static const char *sks[] = {
        "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
        "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
        "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7" };
    static const char *pks[] = {
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
        "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
        "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025" };
    static const char *msgs[] = { "", "72", "af82" };
    static const char *sigs[] = {
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
        "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a" };
    unsigned char sk[32], pk[32], m[4], sig[64];
    unsigned long ml, sl;
    char name[48];
    int i;
    for (i = 0; i < 3; i++) {
        unhex(sks[i], sk);
        unhex(pks[i], pk);
        ml = unhex(msgs[i], m);
        sl = 0;
        dropbear_ed25519_sign(m, ml, sig, &sl, sk, pk);
        sprintf(name, "ed25519 rfc8032 test %d sign", i + 1);
        check(name, sl == 64 && eqhex(sig, 64, sigs[i]));
        sprintf(name, "ed25519 rfc8032 test %d verify", i + 1);
        check(name, dropbear_ed25519_verify(m, ml, sig, 64, pk) == 0);
        sig[i * 20] ^= 1;
        sprintf(name, "ed25519 rfc8032 test %d bad sig", i + 1);
        check(name, dropbear_ed25519_verify(m, ml, sig, 64, pk) != 0);
    }
    /* a fresh key signs and verifies */
    dropbear_ed25519_make_key(pk, sk);
    sl = 0;
    dropbear_ed25519_sign((const unsigned char *)"abc", 3, sig, &sl, sk, pk);
    check("ed25519 fresh key round trip", dropbear_ed25519_verify((const unsigned char *)"abc", 3, sig, sl, pk) == 0);
}

/* ---------------- bignums: RSA, DH ---------------- */

static void mp_hex(mp_int *a, const char *hex)
{
    if (mp_read_radix(a, hex, 16) != MP_OKAY) { fprintf(stderr, "cryptotest: bad hex\n"); exit(2); }
}

static void put_mp(mp_int *a)
{
    int n;
    size_t w;
    char *buf, *p;
    if (mp_radix_size(a, 16, &n) != MP_OKAY || !(buf = malloc(n + 1))) { printf("?"); return; }
    if (mp_to_radix(a, buf, n + 1, &w, 16) != MP_OKAY) { printf("?"); free(buf); return; }
    for (p = buf; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = *p - 'A' + 'a';
    fputs(buf, stdout);
    free(buf);
}

/* a random number below max (dropbear's gen_random_mpint) */
static void random_below(mp_int *max, mp_int *r)
{
    unsigned char buf[600];
    size_t n = mp_ubin_size(max);
    do {
        genrandom(buf, (unsigned int)n);
        mp_from_ubin(r, buf, n);
        mp_mod(r, max, r);
    } while (mp_iszero(r));
}

struct rsakey { mp_int n, e, d, p, q; };

/* EMSA-PKCS1-v1_5 with SHA-256 (dropbear's rsa_pad_em, rsa-sha2-256) */
static void rsa_pad(struct rsakey *k, const unsigned char *msg, unsigned long len, mp_int *em)
{
    static const char *info = "3031300d060960864801650304020105000420";
    unsigned char buf[600];
    unsigned long n = mp_ubin_size(&k->n), hl = 32, i;
    unsigned char di[19];
    unhex(info, di);
    buf[0] = 0; buf[1] = 1;
    for (i = 2; i < n - 32 - 19 - 1; i++) buf[i] = 0xff;
    buf[i++] = 0;
    memcpy(buf + i, di, 19);
    hash_memory(idx_sha256, msg, len, buf + i + 19, &hl);
    mp_from_ubin(em, buf, n);
}

/* dropbear's buf_put_rsa_sign as trinix builds it: base blinding,
 * then CRT with per-prime exponent blinding and a verify of the
 * result (ports/dropbear/src/rsa.c) */
static void rsa_sign(struct rsakey *k, const unsigned char *msg, unsigned long len, unsigned char *sig)
{
    mp_int em, r, s, rinv, emb, pm1, b, bmax, bd, t, m2;
    size_t nsize = mp_ubin_size(&k->n), w;
    mp_init_multi(&em, &r, &s, &rinv, &emb, &pm1, &b, &bmax, &bd, &t, &m2, NULL);
    rsa_pad(k, msg, len, &em);
    random_below(&k->n, &r);
    mp_exptmod(&r, &k->e, &k->n, &s);           /* r^e */
    mp_invmod(&r, &k->n, &rinv);
    mp_mulmod(&em, &s, &k->n, &emb);            /* em * r^e */
    mp_set_u64(&bmax, UINT64_MAX);
    mp_sub_d(&k->p, 1, &pm1);
    mp_mod(&k->d, &pm1, &bd);                   /* dp */
    random_below(&bmax, &b);                    /* 64-bit b */
    mp_mul(&b, &pm1, &t);
    mp_add(&bd, &t, &bd);                       /* dp + b*(p-1) */
    mp_exptmod(&emb, &bd, &k->p, &s);           /* m1 */
    mp_sub_d(&k->q, 1, &pm1);
    mp_mod(&k->d, &pm1, &bd);                   /* dq */
    random_below(&bmax, &b);
    mp_mul(&b, &pm1, &t);
    mp_add(&bd, &t, &bd);                       /* dq + b*(q-1) */
    mp_exptmod(&emb, &bd, &k->q, &m2);          /* m2 */
    mp_invmod(&k->q, &k->p, &t);                /* q^-1 mod p */
    mp_sub(&s, &m2, &bd);
    mp_mulmod(&bd, &t, &k->p, &bd);             /* h */
    mp_mul(&bd, &k->q, &t);
    mp_add(&m2, &t, &t);                        /* s' = m2 + h*q */
    mp_mulmod(&t, &rinv, &k->n, &s);            /* * r^-1 */
    mp_exptmod(&s, &k->e, &k->n, &t);           /* must verify */
    if (mp_cmp(&t, &em) != MP_EQ) { fprintf(stderr, "cryptotest: rsa CRT sign does not verify\n"); exit(1); }
    memset(sig, 0, nsize);
    mp_to_ubin(&s, sig + nsize - mp_ubin_size(&s), nsize, &w);
    mp_clear_multi(&em, &r, &s, &rinv, &emb, &pm1, &b, &bmax, &bd, &t, &m2, NULL);
}

/* dropbear's buf_rsa_verify: s^e mod n == em */
static int rsa_verify(struct rsakey *k, const unsigned char *msg, unsigned long len, const unsigned char *sig,
                      unsigned long slen)
{
    mp_int em, s, m;
    int ok;
    mp_init_multi(&em, &s, &m, NULL);
    rsa_pad(k, msg, len, &em);
    mp_from_ubin(&s, sig, slen);
    ok = mp_cmp(&s, &k->n) == MP_LT && mp_exptmod(&s, &k->e, &k->n, &m) == MP_OKAY && mp_cmp(&m, &em) == MP_EQ;
    mp_clear_multi(&em, &s, &m, NULL);
    return ok;
}

static void rsa_load(struct rsakey *k, const char *path)
{
    unsigned long n;
    char *s = (char *)readfile(path, &n), *line[5];
    int i = 0;
    char *p;
    s = realloc(s, n + 1);
    s[n] = 0;
    for (p = s; *p && i < 5; ) {
        while (*p == '\n' || *p == ' ') p++;
        if (!*p) break;
        line[i++] = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
    }
    if (i < 5) { fprintf(stderr, "cryptotest: %s: want n e d p q\n", path); exit(2); }
    mp_init_multi(&k->n, &k->e, &k->d, &k->p, &k->q, NULL);
    mp_hex(&k->n, line[0]);
    mp_hex(&k->e, line[1]);
    mp_hex(&k->d, line[2]);
    mp_hex(&k->p, line[3]);
    mp_hex(&k->q, line[4]);
    free(s);
}

static void kat_bn(void)
{
    mp_int a, b, c, d;
    unsigned char buf[300];
    size_t w;
    mp_init_multi(&a, &b, &c, &d, NULL);
    /* (2^521 - 1) is prime; 3^(p-1) == 1 (Fermat), via Montgomery */
    mp_2expt(&a, 521);
    mp_sub_d(&a, 1, &a);
    mp_sub_d(&a, 1, &b);
    mp_set(&c, 3);
    mp_exptmod(&c, &b, &a, &d);
    check("bn fermat 2^521-1", mp_cmp_d(&d, 1) == MP_EQ);
    /* a known product and quotient */
    mp_hex(&a, "123456789abcdef0fedcba9876543210ffffffffffffffff");
    mp_hex(&b, "fedcba98765432100123456789abcdef");
    mp_mul(&a, &b, &c);
    mp_to_radix(&c, (char *)buf, sizeof buf, &w, 16);
    check("bn mul", strcmp((char *)buf, "121FA00AD77D7423213D0003E234949BA94941F9D7409C61247D635EF8B928CEFEDCBA9876543211") == 0);
    mp_div(&c, &b, &d, &a);
    check("bn div", mp_iszero(&a) && mp_read_radix(&b, "123456789abcdef0fedcba9876543210ffffffffffffffff", 16) == MP_OKAY
          && mp_cmp(&d, &b) == MP_EQ);
    /* group14: 2^(p-1) == 1 */
    mp_from_ubin(&a, dh_p_14, DH_P_14_LEN);
    mp_sub_d(&a, 1, &b);
    mp_set(&c, DH_G_VAL);
    mp_exptmod(&c, &b, &a, &d);
    check("dh group14 2^(p-1) == 1", mp_cmp_d(&d, 1) == MP_EQ);
    /* group14 key agreement */
    {
        mp_int x, y, gx, gy, k1, k2;
        mp_init_multi(&x, &y, &gx, &gy, &k1, &k2, NULL);
        /* 256-bit exponents keep the test short; tests/os/crypto.sh
         * checks a full 2048-bit one against the host */
        mp_2expt(&gx, 256);
        random_below(&gx, &x);
        random_below(&gx, &y);
        mp_exptmod(&c, &x, &a, &gx);
        mp_exptmod(&c, &y, &a, &gy);
        mp_exptmod(&gy, &x, &a, &k1);
        mp_exptmod(&gx, &y, &a, &k2);
        check("dh group14 agreement", mp_cmp(&k1, &k2) == MP_EQ && mp_cmp_d(&k1, 1) == MP_GT);
        mp_clear_multi(&x, &y, &gx, &gy, &k1, &k2, NULL);
    }
    mp_clear_multi(&a, &b, &c, &d, NULL);
}

/* ---------------- ECC (dropbear's ecdsa.c and kex-ecdh) ---------------- */

static const ltc_ecc_set_type *curve(int bits)
{
    int i;
    for (i = 0; ltc_ecc_sets[i].size; i++)
        if (ltc_ecc_sets[i].size * 8 == bits || (bits == 521 && ltc_ecc_sets[i].size == 66))
            return &ltc_ecc_sets[i];
    fprintf(stderr, "cryptotest: no curve %d\n", bits);
    exit(2);
    return 0;
}

static int hash_for(int bits)
{
    return bits == 256 ? idx_sha256 : bits == 384 ? idx_sha384 : idx_sha512;
}

/* ecc_key from a private scalar */
static int ecc_load_private(const ltc_ecc_set_type *dp, const unsigned char *priv, unsigned long len, ecc_key *key)
{
    ecc_point *G;
    void *prime;
    int err;
    memset(key, 0, sizeof *key);
    key->type = PK_PRIVATE;
    key->idx = -1;
    key->dp = dp;
    if ((err = ltc_init_multi(&key->pubkey.x, &key->pubkey.y, &key->pubkey.z, &key->k, &prime, NULL)) != CRYPT_OK) return err;
    G = ltc_ecc_new_point();
    ltc_mp.unsigned_read(key->k, (unsigned char *)priv, len);
    ltc_mp.read_radix(prime, (char *)dp->prime, 16);
    ltc_mp.read_radix(G->x, (char *)dp->Gx, 16);
    ltc_mp.read_radix(G->y, (char *)dp->Gy, 16);
    ltc_mp.set_int(G->z, 1);
    err = ltc_ecc_mulmod(key->k, G, &key->pubkey, prime, 1);
    ltc_ecc_del_point(G);
    ltc_deinit_multi(prime, NULL);
    return err;
}

static int ecdsa_sign(ecc_key *key, const unsigned char *msg, unsigned long len, void *r, void *s)
{
    unsigned char hash[64];
    unsigned long hl = 64;
    int bits = key->dp->size == 66 ? 521 : key->dp->size * 8;
    void *e, *p;
    ltc_init_multi(&e, &p, NULL);
    hash_memory(hash_for(bits), msg, len, hash, &hl);
    ltc_mp.unsigned_read(e, hash, hl);
    ltc_mp.read_radix(p, (char *)key->dp->order, 16);
    for (;;) {
        ecc_key R;
        if (ecc_make_key_ex(NULL, idx_prng, &R, key->dp) != CRYPT_OK) return 0;
        ltc_mp.mpdiv(R.pubkey.x, p, NULL, r);
        if (ltc_mp.compare_d(r, 0) == LTC_MP_EQ) { ecc_free(&R); continue; }
        ltc_mp.invmod(R.k, p, R.k);
        ltc_mp.mulmod(key->k, r, p, s);
        ltc_mp.add(e, s, s);
        ltc_mp.mpdiv(s, p, NULL, s);
        ltc_mp.mulmod(s, R.k, p, s);
        ecc_free(&R);
        if (ltc_mp.compare_d(s, 0) != LTC_MP_EQ) break;
    }
    ltc_deinit_multi(e, p, NULL);
    return 1;
}

static int ecdsa_verify(ecc_key *key, const unsigned char *msg, unsigned long len, void *r, void *s)
{
    unsigned char hash[64];
    unsigned long hl = 64;
    int bits = key->dp->size == 66 ? 521 : key->dp->size * 8, ok = 0;
    ecc_point *mG = ltc_ecc_new_point(), *mQ = ltc_ecc_new_point();
    void *v, *w, *u1, *u2, *e, *p, *m;
    ltc_init_multi(&v, &w, &u1, &u2, &e, &p, &m, NULL);
    hash_memory(hash_for(bits), msg, len, hash, &hl);
    ltc_mp.unsigned_read(e, hash, hl);
    ltc_mp.read_radix(p, (char *)key->dp->order, 16);
    ltc_mp.read_radix(m, (char *)key->dp->prime, 16);
    if (ltc_mp.compare_d(r, 0) == LTC_MP_EQ || ltc_mp.compare_d(s, 0) == LTC_MP_EQ
        || ltc_mp.compare(r, p) != LTC_MP_LT || ltc_mp.compare(s, p) != LTC_MP_LT) goto out;
    ltc_mp.invmod(s, p, w);
    ltc_mp.mulmod(e, w, p, u1);
    ltc_mp.mulmod(r, w, p, u2);
    ltc_mp.read_radix(mG->x, (char *)key->dp->Gx, 16);
    ltc_mp.read_radix(mG->y, (char *)key->dp->Gy, 16);
    ltc_mp.set_int(mG->z, 1);
    ltc_mp.copy(key->pubkey.x, mQ->x);
    ltc_mp.copy(key->pubkey.y, mQ->y);
    ltc_mp.copy(key->pubkey.z, mQ->z);
    if (ltc_ecc_mul2add(mG, u1, mQ, u2, mG, m) != CRYPT_OK) goto out;
    ltc_mp.mpdiv(mG->x, p, NULL, v);
    ok = ltc_mp.compare(v, r) == LTC_MP_EQ;
out:
    ltc_ecc_del_point(mG);
    ltc_ecc_del_point(mQ);
    ltc_deinit_multi(v, w, u1, u2, e, p, m, NULL);
    return ok;
}

static void kat_ecc(void)
{
    /* RFC 5903 8.1: ECDH on P-256 */
    unsigned char priv[66], pub[140], z[66];
    unsigned long n, pl;
    ecc_key a, b;
    char name[48];
    int bits[3] = { 256, 384, 521 }, i;
    void *r, *s;

    unhex("c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433", priv);
    ecc_load_private(curve(256), priv, 32, &a);
    pl = sizeof pub;
    ecc_ansi_x963_export(&a, pub, &pl);
    check("ecdh p-256 rfc5903 8.1 public", eqhex(pub, pl,
          "04dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c37725811805271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3"));
    unhex("c6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53", priv);
    ecc_load_private(curve(256), priv, 32, &b);
    n = sizeof z;
    ecc_shared_secret(&a, &b, z, &n);
    check("ecdh p-256 rfc5903 8.1 shared", eqhex(z, n, "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de"));
    ecc_free(&a);
    ecc_free(&b);

    /* ECDSA: a fresh key signs, verifies, and a changed message fails
     * (P-256 here; tests/os/crypto.sh checks all three curves against
     * the host) */
    ltc_init_multi(&r, &s, NULL);
    for (i = 0; i < 1; i++) {
        ecc_make_key_ex(NULL, idx_prng, &a, curve(bits[i]));
        ecdsa_sign(&a, (const unsigned char *)"abc", 3, r, s);
        sprintf(name, "ecdsa p-%d sign/verify", bits[i]);
        check(name, ecdsa_verify(&a, (const unsigned char *)"abc", 3, r, s)
              && !ecdsa_verify(&a, (const unsigned char *)"abd", 3, r, s));
        ecc_free(&a);
    }
    ltc_deinit_multi(r, s, NULL);
}

/* ---------------- PRNG ---------------- */

static void kat_random(void)
{
    unsigned char a[64], b[64];
    int i, hist[4] = { 0, 0, 0, 0 }, ok = 1;
    genrandom(a, 64);
    genrandom(b, 64);
    for (i = 0; i < 64; i++) {
        if (a[i] > 255) ok = 0;
        hist[a[i] / 64]++;
    }
    check("genrandom bytes", ok && memcmp(a, b, 64) != 0 && hist[0] && hist[1] && hist[2] && hist[3]);
}

static void kat(void)
{
    kat_sha();
    kat_hmac();
    kat_aes();
    kat_chacha();
    kat_x25519();
    kat_ed25519();
    kat_bn();
    kat_ecc();
    kat_random();
    printf("cryptotest: %d passed, %d failed\n", npass, nfail);
}

/* ---------------- host cross-checks ---------------- */

static void bn_file(const char *path)
{
    unsigned long n;
    char *s = (char *)readfile(path, &n), *p, *f[4];
    mp_int a, b, m, r, q;
    s = realloc(s, n + 1);
    s[n] = 0;
    mp_init_multi(&a, &b, &m, &r, &q, NULL);
    for (p = s; *p; ) {
        int k = 0;
        while (*p == '\n') p++;
        if (!*p) break;
        while (*p && *p != '\n' && k < 4) {
            while (*p == ' ') p++;
            f[k++] = p;
            while (*p && *p != ' ' && *p != '\n') p++;
            if (*p == ' ') *p++ = 0;
        }
        if (*p == '\n') *p++ = 0;
        if (k >= 2) mp_hex(&a, f[1]);
        if (k >= 3) mp_hex(&b, f[2]);
        if (k >= 4) mp_hex(&m, f[3]);
        if (!strcmp(f[0], "mul")) mp_mul(&a, &b, &r);
        else if (!strcmp(f[0], "sqr")) mp_sqr(&a, &r);
        else if (!strcmp(f[0], "div")) { mp_div(&a, &b, &q, &r); put_mp(&q); putchar(' '); }
        else if (!strcmp(f[0], "add")) mp_add(&a, &b, &r);
        else if (!strcmp(f[0], "sub")) mp_sub(&a, &b, &r);
        else if (!strcmp(f[0], "exptmod")) mp_exptmod(&a, &b, &m, &r);
        else if (!strcmp(f[0], "mulmod")) mp_mulmod(&a, &b, &m, &r);
        else if (!strcmp(f[0], "invmod")) mp_invmod(&a, &b, &r);
        else if (!strcmp(f[0], "nextprime")) {      /* as dropbear's genrsa.c */
            mp_copy(&a, &r);
            mp_prime_next_prime(&r, mp_prime_rabin_miller_trials(mp_count_bits(&r)), 0);
        } else if (!strcmp(f[0], "isprime")) {
            mp_bool yes = MP_NO;
            mp_prime_is_prime(&a, mp_prime_rabin_miller_trials(mp_count_bits(&a)), &yes);
            mp_set(&r, yes == MP_YES);
        }
        else { printf("? %s\n", f[0]); continue; }
        put_mp(&r);
        putchar('\n');
    }
    mp_clear_multi(&a, &b, &m, &r, &q, NULL);
}

/* ---------------- benchmarks ---------------- */

/* the user-mode instructions retired so far, in thousands, from the
 * machine's counter (UINSTRET) as /proc/cpuinfo shows it */
static long uinstret(void)
{
    char buf[2048], *p;
    long n = 0, k;
    int fd = open("/proc/cpuinfo", O_RDONLY);
    if (fd < 0) return -1;
    while ((k = read(fd, buf + n, sizeof buf - 1 - n)) > 0) n += k;
    close(fd);
    buf[n] = 0;
    p = strstr(buf, "k user)");
    if (!p) return -1;
    while (p > buf && p[-1] >= '0' && p[-1] <= '9') p--;
    return atol(p);
}

/* n units of work; the verify benchmarks also make one signature */
static void bench1(const char *alg, long n);

/* milliseconds of wall time: the instruction counter is trivm's, the
 * binary machines report 0 for it, so a bench line carries both */
static long benchms(void)
{
#ifdef __trinix__
    return uptime();
#else
    return 0;
#endif
}

static void bench(const char *alg, long n)
{
    long u0 = uinstret(), u1, t0 = benchms();
    bench1(alg, n);
    u1 = uinstret();
    printf("bench %s %ld: %ld thousand instructions, %ld ms\n", alg, n, u1 - u0, benchms() - t0);
}

/* ---------------- /dev/crypto ---------------- */

static int hwfd = -1;

static int hwaes(long op, long mode, const unsigned char *key, long kl, unsigned char *iv,
                 const unsigned char *aad, long al, const unsigned char *src, unsigned char *dst,
                 long len, unsigned char *tag, long *verified)
{
    struct crypto_aes a;
    a.op = op; a.mode = mode; a.keylen = kl; a.key = (long)key; a.iv = (long)iv;
    a.aad = (long)aad; a.aadlen = al; a.src = (long)src; a.dst = (long)dst; a.len = len;
    a.tag = (long)tag; a.verified = -1;
    int r = ioctl(hwfd, CRYPTO_AES, &a);
    if (verified) *verified = a.verified;
    return r;
}

static unsigned long rnd(void)
{
    unsigned char b[8];
    genrandom(b, 8);
    unsigned long v = 0;
    for (int i = 0; i < 8; i++) v = v << 8 | b[i];
    return v;
}

/* AES of this port the slow way: ECB and CBC a block at a time, CTR
 * from the counter iv (GCM's text: from nonce || 2) */
static void swaes(long mode, int dec, const unsigned char *key, long kl, unsigned char *iv,
                  const unsigned char *in, unsigned char *out, long len)
{
    symmetric_key sk;
    aes_setup(key, (int)kl, 0, &sk);
    if (mode == CRYPTO_CTR || mode == CRYPTO_GCM) {
        unsigned char c[16];
        symmetric_CTR ctr;
        memcpy(c, iv, 16);
        if (mode == CRYPTO_GCM) { memcpy(c, iv, 12); c[12] = c[13] = c[14] = 0; c[15] = 2; }
        ctr_start(idx_aes, c, key, (int)kl, 0, CTR_COUNTER_BIG_ENDIAN, &ctr);
        ctr_encrypt(in, out, (unsigned long)len, &ctr);
        if (mode == CRYPTO_CTR) {           /* the next counter: one per block, a partial one too */
            long blocks = (len + 15) / 16;
            for (long b = 0; b < blocks; b++)
                for (int i = 15; i >= 0 && ++iv[i] == 0; i--) ;
        }
        return;
    }
    for (long off = 0; off < len; off += 16) {
        unsigned char x[16], save[16];
        memcpy(save, in + off, 16);
        if (!dec) {
            for (int i = 0; i < 16; i++) x[i] = in[off + i] ^ (mode == CRYPTO_CBC ? iv[i] : 0);
            aes_ecb_encrypt(x, out + off, &sk);
            if (mode == CRYPTO_CBC) memcpy(iv, out + off, 16);
        } else {
            aes_ecb_decrypt(in + off, x, &sk);
            for (int i = 0; i < 16; i++) out[off + i] = x[i] ^ (mode == CRYPTO_CBC ? iv[i] : 0);
            if (mode == CRYPTO_CBC) memcpy(iv, save, 16);
        }
    }
}

static int hwcheck(long n)
{
    static unsigned char p[CRYPTO_MAX], h[CRYPTO_MAX], s[CRYPTO_MAX], back[CRYPTO_MAX], aad[CRYPTO_AAD_MAX];
    static const long modes[4] = { CRYPTO_ECB, CRYPTO_CBC, CRYPTO_CTR, CRYPTO_GCM };
    static const char *names[7] = { "ecb", "cbc", "?", "?", "ctr", "?", "gcm" };
    unsigned char key[32], iv[16], iv2[16], iv3[16], tag[16];
    long fails = 0, v;
    hwfd = open("/dev/crypto", O_RDWR);
    if (hwfd < 0) { perror("cryptotest: /dev/crypto"); return 1; }
    /* SP 800-38D test case 4 */
    hexbytes("feffe9928665731c6d6a8f9467308308", key);
    hexbytes("cafebabefacedbaddecaf888", iv);
    hexbytes("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", p);
    hexbytes("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad);
    if (hwaes(CRYPTO_ENCRYPT, CRYPTO_GCM, key, 16, iv, aad, 20, p, h, 60, tag, 0) < 0) { perror("cryptotest: CRYPTO_AES"); return 1; }
    hexbytes("42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091", s);
    check("hw aes-128-gcm case 4 ciphertext", !memcmp(h, s, 60));
    hexbytes("5bc94fbc3221a5db94fae95ae7121a47", s);
    check("hw aes-128-gcm case 4 tag", !memcmp(tag, s, 16));
    for (long t = 0; t < n; t++) {
        long mode = modes[rnd() % 4], kl = 16 + 8 * (long)(rnd() % 3), len, al = 0;
        unsigned long r = rnd();
        len = r % 3 == 0 ? (long)(rnd() % 64) + 1 : r % 3 == 1 ? (long)(rnd() % 600) + 1 : (long)(rnd() % CRYPTO_MAX) + 1;
        if (mode == CRYPTO_ECB || mode == CRYPTO_CBC) len = (len + 15) & ~15L;
        if (len > CRYPTO_MAX) len = CRYPTO_MAX;
        if (mode == CRYPTO_GCM) al = (long)(rnd() % 40);
        genrandom(key, 32); genrandom(iv, 16); genrandom(p, (unsigned int)len); genrandom(aad, 64);
        memcpy(iv2, iv, 16); memcpy(iv3, iv, 16);
        int bad = 0;
        if (hwaes(CRYPTO_ENCRYPT, mode, key, kl, iv2, aad, al, p, h, len, tag, 0) < 0) { perror("cryptotest: CRYPTO_AES"); bad = 1; }
        swaes(mode, 0, key, kl, iv3, p, s, len);
        if (!bad && memcmp(h, s, (size_t)len)) bad = 2;
        if (!bad && mode != CRYPTO_ECB && mode != CRYPTO_GCM && memcmp(iv2, iv3, 16)) bad = 3;
        memcpy(iv2, iv, 16);
        if (!bad && hwaes(CRYPTO_DECRYPT, mode, key, kl, iv2, aad, al, h, back, len, tag, &v) < 0) bad = 4;
        if (!bad && (memcmp(back, p, (size_t)len) || (mode == CRYPTO_GCM && v != 1))) bad = 5;
        if (!bad && mode == CRYPTO_GCM) {          /* a changed tag: refused, dst untouched */
            memset(back, 0xee, 16);
            tag[rnd() % 16] ^= (unsigned char)(1 + rnd() % 255);
            memcpy(iv2, iv, 16);
            if (hwaes(CRYPTO_DECRYPT, mode, key, kl, iv2, aad, al, h, back, len, tag, &v) < 0 || v != 0 || back[0] != 0xee) bad = 6;
        }
        if (bad) {
            fails++;
            printf("FAIL hw %s key %ld len %ld aad %ld: %s\n", names[mode], kl * 8, len, al,
                   bad == 1 ? "the call failed" : bad == 2 ? "text differs" : bad == 3 ? "next iv differs" :
                   bad == 4 ? "decrypt failed" : bad == 5 ? "decrypt differs" : "a bad tag was not refused");
        }
    }
    printf("%s   hw: %ld random AES operations against this port's AES%s\n", fails ? "FAIL" : "ok", n,
           fails ? "" : ", each decrypted back");
    /* hashes: random lengths in random pieces, against this port's */
    static const long algs[3] = { CRYPTO_SHA256, CRYPTO_SHA384, CRYPTO_SHA512 };
    static const char *hn[7] = { "", "", "", "sha224", "sha256", "sha384", "sha512" };
    long hfails = 0;
    for (long t = 0; t < n / 4 + 4; t++) {
        long alg = algs[t < 3 ? t : (long)(rnd() % 3)], len = t < 3 ? 0 : (long)(rnd() % (3 * CRYPTO_MAX));
        unsigned char want[64], got[64];
        unsigned long wl = sizeof want;
        static unsigned char data[3 * CRYPTO_MAX];
        genrandom(data, (unsigned int)len);
        hash_memory(find_hash(hn[alg]), data, (unsigned long)len, want, &wl);
        struct crypto_hash h;
        h.op = CRYPTO_HASH_INIT; h.alg = alg;
        int bad = ioctl(hwfd, CRYPTO_HASH, &h) < 0;
        for (long off = 0; !bad && off < len;) {
            long k = (long)(rnd() % 3 == 0 ? rnd() % 7 + 1 : rnd() % CRYPTO_MAX + 1);
            if (k > len - off) k = len - off;
            h.op = CRYPTO_HASH_UPDATE; h.data = (long)(data + off); h.len = k;
            bad = ioctl(hwfd, CRYPTO_HASH, &h) < 0;
            off += k;
        }
        h.op = CRYPTO_HASH_FINAL; h.out = (long)got;
        if (!bad) bad = ioctl(hwfd, CRYPTO_HASH, &h) < 0 || h.outlen != (long)wl || memcmp(got, want, wl);
        if (bad) { hfails++; printf("FAIL hw %s of %ld bytes\n", hn[alg], len); }
    }
    {   /* SHA-224 (this port has none): FIPS 180-4's "abc" */
        struct crypto_hash h;
        unsigned char got[64], want[28];
        h.op = CRYPTO_HASH_INIT; h.alg = CRYPTO_SHA224;
        ioctl(hwfd, CRYPTO_HASH, &h);
        h.op = CRYPTO_HASH_UPDATE; h.data = (long)"abc"; h.len = 3;
        ioctl(hwfd, CRYPTO_HASH, &h);
        h.op = CRYPTO_HASH_FINAL; h.out = (long)got;
        hexbytes("23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7", want);
        if (ioctl(hwfd, CRYPTO_HASH, &h) < 0 || h.outlen != 28 || memcmp(got, want, 28)) { hfails++; printf("FAIL hw sha224 of abc\n"); }
    }
    /* one hash at a time: a second file waits (EBUSY) until the first ends */
    {
        int fd2 = open("/dev/crypto", O_RDWR), busy, free2;
        struct crypto_hash h, h2;
        unsigned char got[64];
        h.op = CRYPTO_HASH_INIT; h.alg = CRYPTO_SHA256;
        h2 = h;
        ioctl(hwfd, CRYPTO_HASH, &h);
        busy = ioctl(fd2, CRYPTO_HASH, &h2) < 0 && errno == EBUSY;
        h.op = CRYPTO_HASH_FINAL; h.out = (long)got;
        ioctl(hwfd, CRYPTO_HASH, &h);
        h2.op = CRYPTO_HASH_INIT;
        free2 = ioctl(fd2, CRYPTO_HASH, &h2) == 0;
        close(fd2);                                 /* its close frees it too */
        h.op = CRYPTO_HASH_INIT;
        if (!busy || !free2 || ioctl(hwfd, CRYPTO_HASH, &h) < 0) { hfails++; printf("FAIL hw: one hash at a time (busy %d, then free %d)\n", busy, free2); }
        h.op = CRYPTO_HASH_FINAL;
        ioctl(hwfd, CRYPTO_HASH, &h);
    }
    printf("%s   hw: %ld hashes (SHA-256/384/512, up to 192 KB in random pieces; SHA-224 of abc) against this port's%s\n",
           hfails ? "FAIL" : "ok", n / 4 + 4, hfails ? "" : "; a second hash waits for the first");
    return fails != 0 || hfails != 0 || nfail != 0;
}

static void hwbench(const char *mode, long kb)
{
    static unsigned char in[16384], out[16384];
    unsigned char key[16], iv[16], tag[16];
    long m = !strcmp(mode, "gcm") ? CRYPTO_GCM : !strcmp(mode, "cbc") ? CRYPTO_CBC : !strcmp(mode, "ecb") ? CRYPTO_ECB : CRYPTO_CTR;
    hwfd = open("/dev/crypto", O_RDWR);
    if (hwfd < 0) { perror("cryptotest: /dev/crypto"); exit(1); }
    if (!strcmp(mode, "sha256") || !strcmp(mode, "sha512")) {
        struct crypto_hash h;
        unsigned char d[64];
        memset(in, 0x5a, sizeof in);
        long t0 = benchms();
        h.op = CRYPTO_HASH_INIT; h.alg = mode[3] == '2' ? CRYPTO_SHA256 : CRYPTO_SHA512;
        if (ioctl(hwfd, CRYPTO_HASH, &h) < 0) { perror("cryptotest: CRYPTO_HASH"); exit(1); }
        for (long done = 0; done < kb; done += 16) {
            h.op = CRYPTO_HASH_UPDATE; h.data = (long)in; h.len = 16384;
            if (ioctl(hwfd, CRYPTO_HASH, &h) < 0) { perror("cryptotest: CRYPTO_HASH"); exit(1); }
        }
        h.op = CRYPTO_HASH_FINAL; h.out = (long)d;
        ioctl(hwfd, CRYPTO_HASH, &h);
        long ms = benchms() - t0;
        printf("hwbench %s %ld KB: %ld ms, %ld KB/s\n", mode, kb, ms, ms ? kb * 1000 / ms : 0);
        return;
    }
    memset(key, 7, 16); memset(iv, 9, 16); memset(in, 0x5a, sizeof in);
    long t0 = benchms();
    for (long done = 0; done < kb; done += 16)
        if (hwaes(CRYPTO_ENCRYPT, m, key, 16, iv, in, m == CRYPTO_GCM ? 13 : 0, in, out, 16384, tag, 0) < 0) { perror("cryptotest: CRYPTO_AES"); exit(1); }
    long ms = benchms() - t0;
    printf("hwbench %s %ld KB: %ld ms, %ld KB/s\n", mode, kb, ms, ms ? kb * 1000 / ms : 0);
}

static void bench1(const char *alg, long n)
{
    static unsigned char buf[1024], out[1024];
    unsigned char key[32], iv[16], h[64], sk[32], pk[32];
    unsigned long hl;
    long i;
    memset(buf, 0x5a, sizeof buf);
    memset(key, 7, sizeof key);
    memset(iv, 9, sizeof iv);
    if (!strcmp(alg, "null")) return;
    if (!strcmp(alg, "sha1") || !strcmp(alg, "sha256") || !strcmp(alg, "sha512")) {
        hash_state hs;   /* n KB */
        int idx = hashidx(alg);
        hash_descriptor[idx].init(&hs);
        for (i = 0; i < n; i++) hash_descriptor[idx].process(&hs, buf, 1024);
        hash_descriptor[idx].done(&hs, h);
    } else if (!strcmp(alg, "hmac256")) {     /* n packets of 1 KB */
        for (i = 0; i < n; i++) { hl = 32; hmac_memory(idx_sha256, key, 32, buf, 1024, h, &hl); }
    } else if (!strcmp(alg, "aesctr")) {      /* n KB, AES-128 */
        symmetric_CTR ctr;
        ctr_start(idx_aes, iv, key, 16, 0, CTR_COUNTER_BIG_ENDIAN, &ctr);
        for (i = 0; i < n; i++) ctr_encrypt(buf, out, 1024, &ctr);
        ctr_done(&ctr);
    } else if (!strcmp(alg, "aes256ctr")) {
        symmetric_CTR ctr;
        ctr_start(idx_aes, iv, key, 32, 0, CTR_COUNTER_BIG_ENDIAN, &ctr);
        for (i = 0; i < n; i++) ctr_encrypt(buf, out, 1024, &ctr);
        ctr_done(&ctr);
    } else if (!strcmp(alg, "chacha")) {      /* n KB */
        chacha_state cs;
        chacha_setup(&cs, key, 32, 20);
        chacha_ivctr64(&cs, iv, 8, 0);
        for (i = 0; i < n; i++) chacha_crypt(&cs, buf, 1024, out);
    } else if (!strcmp(alg, "poly1305")) {    /* n KB */
        poly1305_state ps;
        poly1305_init(&ps, key, 32);
        for (i = 0; i < n; i++) poly1305_process(&ps, buf, 1024);
        hl = 16;
        poly1305_done(&ps, h, &hl);
    } else if (!strcmp(alg, "x25519")) {      /* n scalar multiplications */
        for (i = 0; i < n; i++) dropbear_curve25519_scalarmult(h, key, iv[0] == 9 ? buf : buf);
    } else if (!strcmp(alg, "edsign") || !strcmp(alg, "edverify")) {
        unsigned long sl;
        unhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", sk);
        unhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", pk);
        dropbear_ed25519_sign(buf, 64, h, &sl, sk, pk);
        for (i = alg[2] == 's'; i < n; i++) {
            if (alg[2] == 's') dropbear_ed25519_sign(buf, 64, h, &sl, sk, pk);
            else dropbear_ed25519_verify(buf, 64, h, 64, pk);
        }
    } else if (!strncmp(alg, "rsaexp", 6)) {  /* rsaexp@KEYFILE: n raw s^e mod n */
        struct rsakey k;
        unsigned char sig[512];
        mp_int s, m;
        rsa_load(&k, strchr(alg, '@') + 1);
        rsa_sign(&k, buf, 64, sig);
        mp_init_multi(&s, &m, NULL);
        mp_from_ubin(&s, sig, mp_ubin_size(&k.n));
        for (i = 0; i < n; i++) mp_exptmod(&s, &k.e, &k.n, &m);
        mp_clear_multi(&s, &m, NULL);
    } else if (!strncmp(alg, "rsa", 3)) {     /* rsasign@KEYFILE, rsaverify@KEYFILE */
        struct rsakey k;
        unsigned char sig[512];
        rsa_load(&k, strchr(alg, '@') + 1);
        rsa_sign(&k, buf, 64, sig);
        for (i = alg[3] == 's'; i < n; i++) {
            if (alg[3] == 's') rsa_sign(&k, buf, 64, sig);
            else rsa_verify(&k, buf, 64, sig, mp_ubin_size(&k.n));
        }
    } else if (!strncmp(alg, "bn", 2)) {      /* bnOP@BITS: n bignum ops */
        /* op: mul sqr mulmod mont (mul+montgomery_reduce) mod expt
         * (exponent 65537) exptd (full-size exponent); operands are
         * fixed patterns of BITS bits, the modulus odd */
        mp_int a, b, m, r, r2;
        mp_digit rho;
        const char *at = strchr(alg, '@'), *hash = strchr(alg, '#');
        long bits = at ? atol(at + 1) : 2048, nb = bits / 8, j;
        /* bnOP@BITS#CUTOFF: run with both Karatsuba cutoffs at CUTOFF
         * digits (a huge CUTOFF is comba only), for tuning them */
        if (hash) { KARATSUBA_MUL_CUTOFF = KARATSUBA_SQR_CUTOFF = (int)atol(hash + 1); }
        unsigned char ba[1040], bb[1040], bm[1040];
        if (nb < 4 || nb > (long)sizeof ba) { fprintf(stderr, "cryptotest: bn size\n"); exit(2); }
        for (j = 0; j < nb; j++) { ba[j] = (unsigned char)(0xa5 ^ j * 37); bb[j] = (unsigned char)(0x3c ^ j * 91); bm[j] = (unsigned char)(0xc7 ^ j * 53); }
        ba[0] |= 0xc0; bb[0] |= 0xc0; bm[0] |= 0xc0; bm[nb - 1] |= 1;
        mp_init_multi(&a, &b, &m, &r, &r2, NULL);
        mp_from_ubin(&a, ba, nb); mp_from_ubin(&b, bb, nb); mp_from_ubin(&m, bm, nb);
        mp_mod(&a, &m, &a); mp_mod(&b, &m, &b);
        mp_montgomery_setup(&m, &rho);
        if (!strncmp(alg, "bnfromubin", 10)) {
            for (i = 0; i < n; i++) mp_from_ubin(&r, ba, nb);
        } else if (!strncmp(alg, "bntoubin", 8)) {
            size_t w2;
            for (i = 0; i < n; i++) mp_to_ubin(&a, bb, sizeof bb, &w2);
        } else if (!strncmp(alg, "bnmulmod", 8)) {
            for (i = 0; i < n; i++) mp_mulmod(&a, &b, &m, &r);
        } else if (!strncmp(alg, "bnmul", 5)) {
            for (i = 0; i < n; i++) mp_mul(&a, &b, &r);
        } else if (!strncmp(alg, "bnsqr", 5)) {
            for (i = 0; i < n; i++) mp_sqr(&a, &r);
        } else if (!strncmp(alg, "bnmont", 6)) {
            for (i = 0; i < n; i++) { mp_mul(&a, &b, &r); mp_montgomery_reduce(&r, &m, rho); }
        } else if (!strncmp(alg, "bnmod", 5)) {
            mp_mul(&a, &b, &r2);
            for (i = 0; i < n; i++) mp_mod(&r2, &m, &r);
        } else if (!strncmp(alg, "bnexptd", 7)) {
            for (i = 0; i < n; i++) mp_exptmod(&a, &b, &m, &r);
        } else if (!strncmp(alg, "bnexpt", 6)) {
            mp_set(&b, 65537);
            for (i = 0; i < n; i++) mp_exptmod(&a, &b, &m, &r);
        } else {
            fprintf(stderr, "cryptotest: no benchmark %s\n", alg); exit(2);
        }
        (void)r;
        mp_clear_multi(&a, &b, &m, &r, &r2, NULL);
    } else if (!strcmp(alg, "prime1024")) {   /* n 1024-bit primes, as dropbear's genrsa.c */
        mp_int p;
        unsigned char b[128];
        mp_init(&p);
        for (i = 0; i < n; i++) {
            genrandom(b, sizeof b);
            b[0] |= 0xc0;
            mp_from_ubin(&p, b, sizeof b);
            mp_prime_next_prime(&p, mp_prime_rabin_miller_trials(mp_count_bits(&p)), 0);
        }
    } else if (!strcmp(alg, "dh14")) {        /* n group14 exponentiations, 2048-bit exponent */
        mp_int p, g, x, y;
        mp_init_multi(&p, &g, &x, &y, NULL);
        mp_from_ubin(&p, dh_p_14, DH_P_14_LEN);
        mp_set(&g, DH_G_VAL);
        random_below(&p, &x);
        for (i = 0; i < n; i++) mp_exptmod(&g, &x, &p, &y);
    } else if (!strncmp(alg, "ecdh", 4) || !strncmp(alg, "ecdsa", 5)) {  /* ecdh256, ecdsasign384 ... */
        int bits = atoi(alg + strlen(alg) - 3);
        ecc_key a;
        void *r, *s;
        ltc_init_multi(&r, &s, NULL);
        ecc_make_key_ex(NULL, idx_prng, &a, curve(bits));
        if (alg[5] == 'v') ecdsa_sign(&a, buf, 64, r, s);   /* "+ one signature" */
        for (i = 0; i < n; i++) {
            if (alg[3] == 'h') { hl = sizeof h; ecc_shared_secret(&a, &a, h, &hl); }
            else if (alg[5] == 's') ecdsa_sign(&a, buf, 64, r, s);
            else ecdsa_verify(&a, buf, 64, r, s);
        }
    } else {
        fprintf(stderr, "cryptotest: no benchmark %s\n", alg);
        exit(2);
    }
}

static void usage(void)
{
    fprintf(stderr, "usage: cryptotest [kat | hash | hmac | aesctr | chacha | poly1305 | bn | dh14 | rsasign |"
            " rsaverify | x25519 | edkey | edsign | edverify | ecdh | ecdsasign | ecdsaverify | random | hw | hwbench | bench] ...\n");
    exit(2);
}

int main(int argc, char **argv)
{
    static unsigned char a[600], b[600], c[600];
    unsigned char *data;
    unsigned long n, la, lb, lc;
    const char *cmd = argc > 1 ? argv[1] : "kat";
    setup();
    if (!strcmp(cmd, "kat")) {
        if (argc > 2 && !strcmp(argv[2], "-q")) verbose = 0;
        kat();
        return nfail != 0;
    }
    if (!strcmp(cmd, "hash") && argc >= 4) {
        int i;
        for (i = 3; i < argc; i++) {
            data = readfile(argv[i], &n);
            lb = sizeof b;
            if (hash_memory(hashidx(argv[2]), data, n, b, &lb) != CRYPT_OK) return 1;
            puthex(b, lb);
            if (i + 1 < argc) putchar('\n');
            free(data);
        }
    } else if (!strcmp(cmd, "hmac") && argc == 5) {
        la = hexbytes(argv[3], a);
        data = readfile(argv[4], &n);
        lb = sizeof b;
        if (hmac_memory(hashidx(argv[2]), a, la, data, n, b, &lb) != CRYPT_OK) return 1;
        puthex(b, lb);
    } else if (!strcmp(cmd, "aesctr") && argc == 6) {
        symmetric_CTR ctr;
        unsigned char *o;
        la = hexbytes(argv[2], a);
        hexbytes(argv[3], b);
        data = readfile(argv[4], &n);
        o = malloc(n + 1);
        if (ctr_start(idx_aes, b, a, la, 0, CTR_COUNTER_BIG_ENDIAN, &ctr) != CRYPT_OK) return 1;
        /* in uneven pieces */
        for (la = 0; la < n; la += lb) {
            lb = n - la < 1000 ? n - la : 1000;
            ctr_encrypt(data + la, o + la, lb, &ctr);
        }
        writefile(argv[5], o, n);
        return 0;
    } else if (!strcmp(cmd, "chacha") && argc == 7) {
        chacha_state cs;
        unsigned char *o;
        la = hexbytes(argv[2], a);
        lb = hexbytes(argv[3], b);
        data = readfile(argv[5], &n);
        o = malloc(n + 1);
        if (chacha_setup(&cs, a, la, 20) != CRYPT_OK) return 1;
        if (chacha_ivctr32(&cs, b, lb, (ulong32)atol(argv[4])) != CRYPT_OK) return 1;
        for (la = 0; la < n; la += lb) {
            lb = n - la < 777 ? n - la : 777;
            chacha_crypt(&cs, data + la, lb, o + la);
        }
        writefile(argv[6], o, n);
        return 0;
    } else if (!strcmp(cmd, "chacha64") && argc == 7) {   /* SSH's form: 8-byte nonce, 64-bit counter */
        chacha_state cs;
        unsigned char *o;
        la = hexbytes(argv[2], a);
        lb = hexbytes(argv[3], b);
        data = readfile(argv[5], &n);
        o = malloc(n + 1);
        if (chacha_setup(&cs, a, la, 20) != CRYPT_OK) return 1;
        if (chacha_ivctr64(&cs, b, lb, (ulong64)atol(argv[4])) != CRYPT_OK) return 1;
        for (la = 0; la < n; la += lb) {
            lb = n - la < 333 ? n - la : 333;
            chacha_crypt(&cs, data + la, lb, o + la);
        }
        writefile(argv[6], o, n);
        return 0;
    } else if (!strcmp(cmd, "x25519iter") && argc == 3) {
        x25519_iterate(atol(argv[2]), c);
        puthex(c, 32);
    } else if (!strcmp(cmd, "poly1305") && argc == 4) {
        hexbytes(argv[2], a);
        data = readfile(argv[3], &n);
        lb = 16;
        if (poly1305_memory(a, 32, data, n, b, &lb) != CRYPT_OK) return 1;
        puthex(b, lb);
    } else if (!strcmp(cmd, "bn") && argc == 3) {
        bn_file(argv[2]);
        return 0;
    } else if (!strcmp(cmd, "dh14") && argc == 3) {
        mp_int p, g, x, y;
        mp_init_multi(&p, &g, &x, &y, NULL);
        mp_from_ubin(&p, dh_p_14, DH_P_14_LEN);
        mp_set(&g, DH_G_VAL);
        mp_hex(&x, hexarg(argv[2]));
        mp_exptmod(&g, &x, &p, &y);
        put_mp(&y);
    } else if (!strcmp(cmd, "rsasign") && argc == 4) {
        struct rsakey k;
        rsa_load(&k, argv[2]);
        data = readfile(argv[3], &n);
        rsa_sign(&k, data, n, a);
        puthex(a, mp_ubin_size(&k.n));
    } else if (!strcmp(cmd, "rsaverify") && argc == 5) {
        struct rsakey k;
        rsa_load(&k, argv[2]);
        la = hexbytes(argv[3], a);
        data = readfile(argv[4], &n);
        printf(rsa_verify(&k, data, n, a, la) ? "good" : "bad");
    } else if (!strcmp(cmd, "x25519") && argc == 4) {
        hexbytes(argv[2], a);
        hexbytes(argv[3], b);
        dropbear_curve25519_scalarmult(c, a, b);
        puthex(c, 32);
    } else if (!strcmp(cmd, "edkey") && argc == 2) {
        dropbear_ed25519_make_key(b, a);
        puthex(a, 32);
        putchar(' ');
        puthex(b, 32);
    } else if (!strcmp(cmd, "edsign") && argc == 5) {
        hexbytes(argv[2], a);
        hexbytes(argv[3], b);
        data = readfile(argv[4], &n);
        dropbear_ed25519_sign(data, n, c, &lc, a, b);
        puthex(c, lc);
    } else if (!strcmp(cmd, "edverify") && argc == 5) {
        hexbytes(argv[2], a);
        lb = hexbytes(argv[3], b);
        data = readfile(argv[4], &n);
        printf(dropbear_ed25519_verify(data, n, b, lb, a) == 0 ? "good" : "bad");
    } else if (!strcmp(cmd, "ecdh") && argc == 5) {
        ecc_key k, peer;
        const ltc_ecc_set_type *dp = curve(atoi(argv[2]));
        la = hexbytes(argv[3], a);
        lb = hexbytes(argv[4], b);
        ecc_load_private(dp, a, la, &k);
        if (ecc_ansi_x963_import_ex(b, lb, &peer, (ltc_ecc_set_type *)dp) != CRYPT_OK) return 1;
        lc = sizeof c;
        if (ecc_shared_secret(&k, &peer, c, &lc) != CRYPT_OK) return 1;
        puthex(c, lc);
    } else if (!strcmp(cmd, "ecdsasign") && argc == 5) {
        ecc_key k;
        void *r, *s;
        const ltc_ecc_set_type *dp = curve(atoi(argv[2]));
        la = hexbytes(argv[3], a);
        data = readfile(argv[4], &n);
        ecc_load_private(dp, a, la, &k);
        ltc_init_multi(&r, &s, NULL);
        ecdsa_sign(&k, data, n, r, s);
        put_mp(r);
        putchar(' ');
        put_mp(s);
    } else if (!strcmp(cmd, "ecdsaverify") && argc == 7) {
        ecc_key k;
        void *r, *s;
        const ltc_ecc_set_type *dp = curve(atoi(argv[2]));
        la = hexbytes(argv[3], a);
        data = readfile(argv[6], &n);
        if (ecc_ansi_x963_import_ex(a, la, &k, (ltc_ecc_set_type *)dp) != CRYPT_OK) return 1;
        ltc_init_multi(&r, &s, NULL);
        ltc_mp.read_radix(r, hexarg(argv[4]), 16);
        ltc_mp.read_radix(s, hexarg(argv[5]), 16);
        printf(ecdsa_verify(&k, data, n, r, s) ? "good" : "bad");
    } else if (!strcmp(cmd, "random") && argc == 3) {
        n = atol(argv[2]);
        data = malloc(n + 1);
        genrandom(data, n);
        puthex(data, n);
    } else if (!strcmp(cmd, "hw") && argc <= 3) {
        return hwcheck(argc == 3 ? atol(argv[2]) : 200);
    } else if (!strcmp(cmd, "hwbench") && argc == 4) {
        hwbench(argv[2], atol(argv[3]));
        return 0;
    } else if (!strcmp(cmd, "bench") && argc == 4) {
        bench(argv[2], atol(argv[3]));
        return 0;
    } else usage();
    putchar('\n');
    return 0;
}
