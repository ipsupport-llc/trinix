/* tlsget - a TLS 1.3 client from the shell, the TLS library's test and
 * measuring tool (TRINIX.md).
 *
 *   tlsget [-k] [-q] [-s chacha|aes|aes256] [-c CAFILE] [-n NAME] HOST PORT [PATH]
 *   tlsget -t                  known-answer tests (AES-GCM, HKDF, X.509 times)
 *
 * Connects, does the handshake (-k: without checking the certificate;
 * -n: check it for NAME instead of HOST), prints the cipher suite and
 * the handshake's wall time and user-mode instructions, then with PATH
 * an HTTP/1.0 GET of it and the response (-q: only its size). */
#include "tlsint.h"
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

static long rd(void *arg, unsigned char *b, long n) { return (long)recv(*(int *)arg, b, (size_t)n, 0); }
static long wr(void *arg, const unsigned char *b, long n) { return (long)send(*(int *)arg, b, (size_t)n, 0); }

/* the user-mode instructions so far, in thousands (/proc/cpuinfo), or -1 */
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

/* milliseconds: trinix's uptime() (its gettimeofday mixes two clocks) */
static long ms(void)
{
#ifdef __trinix__
    return uptime();
#endif
    struct timeval tv;
    gettimeofday(&tv, 0);
    return (long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static int hexval(int c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

static long unhex(const char *s, unsigned char *out)
{
    long n = 0;
    for (; s[0] && s[1]; s += 2) out[n++] = (unsigned char)(hexval(s[0]) * 16 + hexval(s[1]));
    return n;
}

static int fails;

static void check(const char *name, const unsigned char *got, const char *hex)
{
    unsigned char w[256];
    long n = unhex(hex, w);
    int ok = !memcmp(got, w, n);
    if (!ok) fails++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

/* gcm.c and record.c's key schedule against published values */
static void kat(void)
{
    unsigned char k[16], iv[12], p[64], a[20], h[16], zero[16], j[16], ej0[16], tag[16], out[64];
    struct ghash g;
    symmetric_key sk;
    long y[GHASH_WORDS], i;
    tls_setup();
    /* the GCM specification's test case 4 (AES-128) */
    unhex("feffe9928665731c6d6a8f9467308308", k);
    unhex("cafebabefacedbaddecaf888", iv);
    unhex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", p);
    unhex("feedfacedeadbeeffeedfacedeadbeefabaddad2", a);
    memset(zero, 0, 16);
    aes_setup(k, 16, 0, &sk);
    aes_ecb_encrypt(zero, h, &sk);
    ghash_init(&g, h);
    memcpy(j, iv, 12);
    j[12] = j[13] = j[14] = 0;
    j[15] = 1;
    aes_ecb_encrypt(j, ej0, &sk);
    for (i = 0; i < 60; i += 16) {
        unsigned char ks[16];
        long m;
        j[15]++;
        aes_ecb_encrypt(j, ks, &sk);
        for (m = 0; m < 16 && i + m < 60; m++) out[i + m] = (unsigned char)(p[i + m] ^ ks[m]);
    }
    check("aes-128-gcm case 4 ciphertext", out, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091");
    ghash_zero(y);
    ghash_add(&g, y, a, 20);
    ghash_add(&g, y, out, 60);
    ghash_tag(&g, y, 20, 60, ej0, tag);
    check("aes-128-gcm case 4 tag", tag, "5bc94fbc3221a5db94fae95ae7121a47");
    /* RFC 8448 3: the handshake secret's traffic secrets from its values */
    {
        unsigned char hs[32], th[32], out2[32], early[32], derived[32];
        unhex("1dc826e93606aa6fdc0aadc12f741b01046aa6b99f691ed221a9f0ca043fbeac", hs);
        unhex("860c06edc07858ee8e78f0e7428c58edd6b43f2ca3e6e95f02ed063cf0e1cad8", th);
        tls_expand_label(tls_sha256, hs, "c hs traffic", th, 32, out2, 32);
        check("rfc 8448 client handshake traffic secret", out2, "b3eddb126e067f35a780b3abf45e2d8f3b1a950738f52e9600746a0e27a55a21");
        tls_expand_label(tls_sha256, out2, "key", 0, 0, out2, 16);
        check("rfc 8448 client handshake key", out2, "dbfaa693d1762c5b666af5d950258d01");
        memset(zero, 0, 16);
        memset(early, 0, 32);
        tls_hkdf_extract(tls_sha256, early, early, 32, early);
        check("rfc 8448 early secret", early, "33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10f170f92a");
        tls_derive(tls_sha256, early, "derived", 0, derived);
        check("rfc 8448 derived", derived, "6f2615a108c702c5678f54fc9dbab69716c076189c48250cebeac3576c3611ba");
    }
    printf("%s\n", fails ? "kat FAIL" : "kat ok");
    exit(fails != 0);
}

/* tlsget -g KB: GHASH over KB kilobytes, its time and instructions */
static void gbench(long kb)
{
    struct ghash g;
    unsigned char h[16], buf[1024];
    long y[8], i, t0, u0;
    tls_setup();
    memset(h, 7, 16);
    memset(buf, 0x5a, sizeof buf);
    ghash_init(&g, h);
    ghash_zero(y);
    t0 = ms();
    u0 = uinstret();
    for (i = 0; i < kb; i++) ghash_add(&g, y, buf, 1024);
    printf("ghash %ld KB: %ld ms, %ld million user instructions (state %ld)\n",
           kb, ms() - t0, u0 < 0 ? -1 : (uinstret() - u0) / 1000, y[0]);
    exit(0);
}

int main(int argc, char **argv)
{
    int verify = 1, quiet = 0, suite = 0, fd, i = 1;
    const char *cafile = "/etc/ssl/certs/ca-certificates.crt", *name = 0, *host, *path = 0;
    struct tls_io io;
    struct tls_ca *ca;
    struct tls *t;
    struct sockaddr_in sa;
    struct hostent *he;
    long t0, u0, t1, u1, total = 0, n;
    unsigned char buf[4096];
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-t")) kat();
        else if (!strcmp(argv[i], "-g") && i + 1 < argc) gbench(atol(argv[++i]));
        else if (!strcmp(argv[i], "-k")) verify = 0;
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) { i++; suite = !strcmp(argv[i], "aes") ? 0x1301 : !strcmp(argv[i], "aes256") ? 0x1302 : 0x1303; }
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) cafile = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) name = argv[++i];
        else break;
    }
    if (argc - i < 2) {
        fprintf(stderr, "usage: tlsget [-k] [-q] [-s chacha|aes|aes256] [-c CAFILE] [-n NAME] HOST PORT [PATH]\n       tlsget -t\n       tlsget -g KB\n");
        return 2;
    }
    host = argv[i];
    if (argc - i > 2) path = argv[i + 2];
    tls_setup();
    ca = tls_ca_new();
    t0 = ms();
    u0 = uinstret();
    if (verify && tls_ca_load(ca, cafile) < 0) { fprintf(stderr, "tlsget: cannot read %s\n", cafile); return 1; }
    printf("%ld trust anchors from %s (%ld ms, %ld million user instructions)\n", tls_ca_count(ca), cafile, ms() - t0,
           u0 < 0 ? -1 : (uinstret() - u0) / 1000);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(atoi(argv[i + 1]));
    if (!inet_aton(host, &sa.sin_addr)) {
        if (!(he = gethostbyname(host))) { fprintf(stderr, "tlsget: unknown host %s\n", host); return 1; }
        memcpy(&sa.sin_addr, he->h_addr_list[0], he->h_length);
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) { perror("tlsget: connect"); return 1; }
    io.arg = &fd;
    io.recv = rd;
    io.send = wr;
    t = tls_new(&io, ca, name ? name : host, verify);
    if (suite) tls_offer(t, suite);
    t0 = ms();
    u0 = uinstret();
    if (tls_handshake(t)) {
        struct tls_err *e = tls_error(t);
        printf("handshake failed: [%s] %s (code %d)\n", e->reason, e->msg, e->code);
        return 1;
    }
    t1 = ms();
    u1 = uinstret();
    printf("%s, handshake %ld ms, %ld million user instructions\n", tls_suite(t), t1 - t0, u0 < 0 ? -1 : (u1 - u0) / 1000);
    if (path) {
        n = snprintf((char *)buf, sizeof buf, "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", path, name ? name : host);
        if (tls_write(t, buf, n) < 0) { printf("write failed: %s\n", tls_error(t)->msg); return 1; }
        while ((n = tls_read(t, buf, sizeof buf)) > 0) {
            total += n;
            if (!quiet) fwrite(buf, 1, (size_t)n, stdout);
        }
        if (n < 0) { printf("read failed: [%s] %s\n", tls_error(t)->reason, tls_error(t)->msg); return 1; }
        printf("%s%ld bytes in %ld ms\n", quiet ? "" : "\n", total, ms() - t1);
    }
    tls_close(t);
    close(fd);
    return 0;
}
