/* terntest.c - tests/arch/tern.sh: the portable side of <tern.h> and
 * the ternary libc code that uses it, built by the host's cc (docs/ARCH.md
 * step C3). The host libc's headers come first (-idirafter os/include).
 *
 *   terntest ops                 every t_* against a digit-by-digit model
 *   terntest digits MODEL TEST   libtnn on the digits test set: every
 *                                logit equal to the reference's
 *   terntest tlm                 the C twins of tlm_s.tas against
 *                                tlm_dense1's generic loop
 *   terntest crypt KEY SETTING   crypt(3), SHA-512 on emulated trits */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <tern.h>
#include <tnn.h>

/* ---- a model of the word: 27 digits, nothing shared with tern.h ---- */
static void digits(long x, int *t)
{
    long m = 7625597484987L;                  /* 3^27: the low 27 trits */
    x %= m;
    if (x > m / 2) x -= m;
    if (x < -(m / 2)) x += m;
    for (int i = 0; i < 27; i++) {
        long r = ((x % 3) + 3) % 3;
        if (r == 2) r = -1;
        t[i] = (int)r;
        x = (x - r) / 3;
    }
}

static long undigits(const int *t)
{
    long v = 0;
    for (int i = 26; i >= 0; i--) v = v * 3 + t[i];
    return v;
}

static unsigned long long seed = 88172645463325252ULL;
static long rnd(void)                           /* xorshift64 */
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (long)(seed >> 1);
}

static long sample(int k)                       /* words of every size */
{
    long m = 1;
    for (int i = 0, n = k % 28; i < n; i++) m *= 3;
    switch (k % 5) {
    case 0: return (m - 1) / 2;
    case 1: return -((m - 1) / 2);
    case 2: return rnd() % m - m / 2;
    case 3: return rnd() % 7625597484987L - 3812798742493L;
    default: return rnd() % 40000000000000L - 20000000000000L;  /* beyond a word */
    }
}

static int ops(void)
{
    int bad = 0, x[27], y[27], r[27];
    long n = 0;
    for (int k = 0; k < 200000 && bad < 10; k++) {
        long a = sample(k), b = sample(k / 3 + 7), want, got;
        digits(a, x);
        digits(b, y);
        long s = 0, d = 0;
        for (int i = 0; i < 27; i++) { s += x[i]; d += x[i] * y[i]; }
#define CHECK(name, expr, ref) \
        got = (expr); want = (ref); n++; \
        if (got != want) { printf("FAIL %s(%ld, %ld): %ld, want %ld\n", name, a, b, got, want); bad++; }
        CHECK("t_sum", t_sum(a), s)
        CHECK("t_dot", t_dot(a, b), d)
        for (int i = 0; i < 27; i++) r[i] = x[i] * y[i];
        CHECK("t_mul", t_mul(a, b), undigits(r))
        for (int i = 0; i < 27; i++) r[i] = x[i] < y[i] ? x[i] : y[i];
        CHECK("t_min", t_min(a, b), undigits(r))
        for (int i = 0; i < 27; i++) r[i] = x[i] > y[i] ? x[i] : y[i];
        CHECK("t_max", t_max(a, b), undigits(r))
        int sh = (int)(k % 59) - 29;
        for (int i = 0; i < 27; i++) r[i] = i - sh >= 0 && i - sh < 27 ? x[i - sh] : 0;
        CHECK("t_shl", t_shl(a, sh), undigits(r))
        int pos = k % 27, len = 1 + (k / 27) % (27 - pos);
        for (int i = 0; i < 27; i++) r[i] = i < len ? x[pos + i] : 0;
        CHECK("t_ext", t_ext(a, pos, len), undigits(r))
        for (int i = 0; i < 27; i++) r[i] = i >= pos && i < pos + len ? y[i - pos] : x[i];
        CHECK("t_ins", t_ins(a, b, pos, len), undigits(r))
    }
    printf("%s tern ops: %ld results\n", bad ? "FAIL" : "ok", n);
    return bad != 0;
}

/* ---- libtnn on the digits test set (os/bin/tnn.c's loop) ---- */
static char line[8192];

static int digits_test(const char *model, const char *set)
{
    struct tnn_model m;
    long n, npix, agree = 0, done = 0;
    FILE *f;
    if (tnn_load(&m, model) < 0 || !(f = fopen(set, "r")) || !fgets(line, sizeof line, f) ||
        sscanf(line, "TNNTEST %ld %ld", &n, &npix) != 2) {
        printf("FAIL digits: cannot read %s or %s\n", model, set);
        return 1;
    }
    long nout = m.layer[m.nlayers - 1].rows, x[1024], logits[64];
    for (long i = 0; i < n; i++) {
        long hl[64], host;
        char *p = line;
        if (!fgets(line, sizeof line, f)) break;
        strtol(p, &p, 10);                       /* the label */
        host = strtol(p, &p, 10);
        for (long k = 0; k < nout; k++) hl[k] = strtol(p, &p, 10);
        if (!fgets(line, sizeof line, f)) break;
        for (long k = 0; k < npix; k++) x[k] = line[k] - '0';
        int same = tnn_forward(&m, x, logits) == host;
        for (long k = 0; k < nout; k++) if (logits[k] != hl[k]) same = 0;
        agree += same;
        done++;
    }
    fclose(f);
    tnn_free(&m);
    printf("%s digits: logits equal to the reference's: %ld/%ld\n",
           agree == done && done == n ? "ok" : "FAIL", agree, done);
    return !(agree == done && done == n);
}

/* ---- the language model's kernels ---- */
void tlm_planes(const long *q, long n, int np, long *pl);
void tlm_dense1(const long *w, long rows, long nw, const long *pl, int np, long *acc);
void tlm_head45(const long *w, long rows, long nw, const long *pl, long *acc, long stride);

/* tlm.c's callers of tlmpar.c (threads), on one thread here */
void tlm_dense(const long *w, long rows, long nw, const long *pl, int np, long *acc)
{
    tlm_dense1(w, rows, nw, pl, np, acc);
}

void tlm_head4(const long *w, long rows, long nw, const long *pl, long *acc)
{
    tlm_head45(w, rows, nw, pl, acc, rows * nw);
}

void tlm_par(void (*fn)(void *a, int k, long r0, long r1), void *a, long rows)
{
    fn(a, 0, 0, rows);
}

void tlm_threads(void) {}              /* tlmtok.c's load makes no pool here */

static int tlm_test(void)
{
    enum { ROWS = 37, COLS = 300, NW = (COLS + 26) / 27 };
    static long w[4 * ROWS * NW], q[COLS], pl[5 * NW], pl6[6 * NW], acc[ROWS], want[ROWS];
    int bad = 0;
    for (int t = 0; t < 20; t++) {
        for (long i = 0; i < 4 * ROWS * NW; i++) w[i] = rnd() % 7625597484987L - 3812798742493L;
        for (long i = 0; i < COLS; i++) q[i] = rnd() % 243 - 121;      /* 5 planes */
        tlm_planes(q, COLS, 5, pl);
        for (long r = 0; r < ROWS; r++) {             /* the definition, digit by digit */
            long s = 0, s4 = 0;
            for (long i = 0; i < COLS; i++) {
                int d[27], t4 = 0;
                digits(w[r * NW + i / 27], d);
                s += d[i % 27] * q[i];
                for (int k = 3; k >= 0; k--) {
                    digits(w[k * ROWS * NW + r * NW + i / 27], d);
                    t4 = 3 * t4 + d[i % 27];
                }
                s4 += t4 * q[i];
            }
            want[r] = s;
            acc[r] = s4;                              /* kept for the head below */
        }
        long head[ROWS];
        memcpy(head, acc, sizeof head);
        tlm_dense1(w, ROWS, NW, pl, 5, acc);          /* tlm_mv5's twin */
        for (long r = 0; r < ROWS; r++) if (acc[r] != want[r]) bad++;
        tlm_planes(q, COLS, 6, pl6);
        tlm_dense1(w, ROWS, NW, pl6, 6, acc);         /* the generic loop, 6 planes */
        for (long r = 0; r < ROWS; r++) if (acc[r] != want[r]) bad++;
        tlm_head4(w, ROWS, NW, pl, acc);              /* tlm_head45's twin */
        for (long r = 0; r < ROWS; r++) if (acc[r] != head[r]) bad++;
    }
    printf("%s tlm kernels: %d wrong sums\n", bad ? "FAIL" : "ok", bad);
    return bad != 0;
}

/* ---- crypt.c (libc's crypt, renamed: the host has its own) ---- */
char *trinix_crypt(char *key, char *salt);

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "ops")) return ops();
    if (argc > 3 && !strcmp(argv[1], "digits")) return digits_test(argv[2], argv[3]);
    if (argc > 1 && !strcmp(argv[1], "tlm")) return tlm_test();
    if (argc > 3 && !strcmp(argv[1], "crypt")) {
        char *h = trinix_crypt(argv[2], argv[3]);
        printf("%s\n", h ? h : "(null)");
        return !h;
    }
    fprintf(stderr, "usage: terntest ops | digits MODEL TEST | tlm | crypt KEY SETTING\n");
    return 2;
}
