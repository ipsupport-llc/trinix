/* tlmtok.c - loading a TLM1 model (<tnn.h>, nn/trilm/convert.py writes
 * it) and its tokenizer: GPT-NeoX byte-level BPE. nn/trilm/tlm.py does
 * the same on the host. The tokenizer works on code points: on trivm a
 * string is one code point per tryte, on a byte machine it is UTF-8
 * text (docs/TRYTON.md), decoded here and encoded back in piece(). */
#include <tnn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define HDR 64
#define NCLS 9842                      /* character classes for code points 0..9841 */

/* words from the model file in this machine's form (<tnn.h>): on
 * trivm the file's trytes are the words in memory already; on a byte
 * machine each word is 8 bytes of BCT (2 bits a trit, the trit codes
 * 1 and 2 for +1 and -1), decoded here a trit at a time */
int tlm_rdw(int fd, long *p, long words)
{
    char *c = (char *)p;
    long n = words * TLM_WBYTES;
    while (n > 0) {
        long k = read(fd, c, n);
        if (k <= 0) return -1;
        c += k;
        n -= k;
    }
#ifndef __trivm__
    for (long i = 0; i < words; i++) {
        unsigned char *b = (unsigned char *)p + 8 * i;
        unsigned long u = 0;
        long v = 0, pw = 1;
        for (int j = 7; j >= 0; j--) u = u * 256 + b[j];   /* u now holds b[0..7] over p[i] */
        for (int j = 0; j < 27; j++, pw *= 3) {
            unsigned long code = u % 4;
            u /= 4;
            if (code == 1) v += pw;
            else if (code == 2) v -= pw;
        }
        p[i] = v;
    }
#endif
    return 0;
}

/* tryte k of a word: its balanced 9-trit field (the fields pack
 * 3 tryte values a word in the file: embeddings, token bytes,
 * character classes) */
long tlm_tryte(long w, int k)
{
    for (;;) {
        long r = w % 19683;            /* 3^9 */
        if (r > 9841) r -= 19683;
        else if (r < -9841) r += 19683;
        if (!k) return r;
        k--;
        w = (w - r) / 19683;
    }
}

#define rdw(fd, p, words) tlm_rdw(fd, (long *)(p), words)

static long *rdnew(int fd, long words, int *bad)
{
    long *p = malloc((words ? words : 1) * sizeof(long));
    if (!p || rdw(fd, p, words) < 0) *bad = 1;
    return p;
}

/* n values packed 3 trytes a word in the file (token bytes and
 * character classes, each 0..255) as n unsigned chars */
static unsigned char *rdtrytes(int fd, long n, int *bad)
{
    long *w = rdnew(fd, (n + 2) / 3, bad);
    unsigned char *p = malloc(n ? n : 1);
    if (!p) *bad = 1;
    if (!*bad)
        for (long i = 0; i < n; i++) p[i] = (unsigned char)tlm_tryte(w[i / 3], (int)(i % 3));
    free(w);
    return p;
}

#ifndef __trivm__
static int rdbytes(int fd, unsigned char *p, long n)
{
    while (n > 0) {
        long k = read(fd, p, n);
        if (k <= 0) return -1;
        p += k;
        n -= k;
    }
    return 0;
}

/* a ternary matrix read straight from its BCT bytes to one signed
 * char a trit (rows * cols), in blocks of rows: 2 bits a trit in
 * each 8-byte word, codes 1 and 2 for +1 and -1 (<tnn.h>) */
#define RD8ROWS 512

static signed char *rdmat8(int fd, long rows, long cols, int *bad)
{
    long nw = (cols + 26) / 27;
    signed char *p = malloc(rows * cols ? rows * cols : 1);
    unsigned char *buf = malloc(nw * 8 * RD8ROWS ? nw * 8 * RD8ROWS : 1);
    if (!p || !buf) *bad = 1;
    for (long r0 = 0; r0 < rows && !*bad; r0 += RD8ROWS) {
        long nr = rows - r0 < RD8ROWS ? rows - r0 : RD8ROWS;
        if (rdbytes(fd, buf, nr * nw * 8) < 0) { *bad = 1; break; }
        for (long r = 0; r < nr; r++)
            for (long c = 0; c < nw; c++) {
                unsigned char *b = buf + (r * nw + c) * 8;
                unsigned long u = 0;
                for (int j = 7; j >= 0; j--) u = u * 256 + b[j];
                for (long k = 0; k < 27 && c * 27 + k < cols; k++) {
                    unsigned long code = u % 4;
                    u /= 4;
                    p[(r0 + r) * cols + c * 27 + k] = (signed char)(code == 1 ? 1 : code == 2 ? -1 : 0);
                }
            }
    }
    free(buf);
    return p;
}

/* the head the same way, its hplanes planes summed into one value a
 * signed char (hplanes <= 5, so |value| <= 121; the caller keeps the
 * packed form for more) */
static signed char *rdhead8(int fd, long vocab, long dim, long hplanes, int *bad)
{
    long nw = (dim + 26) / 27, pw = 1;
    signed char *p = calloc(vocab * dim ? vocab * dim : 1, 1);
    unsigned char *buf = malloc(nw * 8 * RD8ROWS ? nw * 8 * RD8ROWS : 1);
    if (!p || !buf) *bad = 1;
    for (long i = 0; i < hplanes && !*bad; i++, pw *= 3)
        for (long r0 = 0; r0 < vocab && !*bad; r0 += RD8ROWS) {
            long nr = vocab - r0 < RD8ROWS ? vocab - r0 : RD8ROWS;
            if (rdbytes(fd, buf, nr * nw * 8) < 0) { *bad = 1; break; }
            for (long r = 0; r < nr; r++)
                for (long c = 0; c < nw; c++) {
                    unsigned char *b = buf + (r * nw + c) * 8;
                    unsigned long u = 0;
                    for (int j = 7; j >= 0; j--) u = u * 256 + b[j];
                    for (long k = 0; k < 27 && c * 27 + k < dim; k++) {
                        unsigned long code = u % 4;
                        u /= 4;
                        if (code) p[(r0 + r) * dim + c * 27 + k] += (signed char)(code == 1 ? pw : -pw);
                    }
                }
        }
    free(buf);
    return p;
}
#endif

static long hslot(long a, long b, long size)
{
    long h = (a * 50331 + b) % size;
    return h < 0 ? h + size : h;
}

int tlm_load(struct tnn_model *m, const char *path)
{
    long h[HDR], nw;
    int bad = 0, fd = open(path, O_RDONLY);
    struct tlm *t;
    memset(m, 0, sizeof *m);
    if (fd < 0) { fprintf(stderr, "tlm: cannot open %s\n", path); return -1; }
    if (rdw(fd, h, HDR) < 0 || h[0] != TLM_MAGIC || h[1] != 1) {
        fprintf(stderr, "tlm: %s is not a TLM1 model\n", path);
        close(fd);
        return -1;
    }
    t = calloc(1, sizeof *t);
    t->fd = fd;
    t->dim = h[2]; t->nlayers = h[3]; t->nheads = h[4]; t->hdim = h[5]; t->ffn = h[6];
    t->vocab = h[7]; t->ctx = h[8]; t->aplanes = h[9]; t->hplanes = h[10]; t->nexp = h[11];
    t->eos = h[12]; t->ntok = h[13]; t->nmerge = h[14];
    t->qmax = 1;
    for (long i = 0; i < t->aplanes; i++) t->qmax *= 3;
    t->qmax = (t->qmax - 1) / 2;
    t->off_emb = h[20];
    t->erow = 2 + (t->dim + 2) / 3;
    lseek(fd, h[16] * TLM_WBYTES, SEEK_SET);
    t->eh = rdnew(fd, t->nexp, &bad);
    t->el = rdnew(fd, 729, &bad);
    t->cos = rdnew(fd, t->ctx * t->hdim / 2, &bad);
    t->sin = rdnew(fd, t->ctx * t->hdim / 2, &bad);
    lseek(fd, h[17] * TLM_WBYTES, SEEK_SET);
    t->layer = calloc(t->nlayers, sizeof(struct tlm_layer));
    for (long l = 0; l < t->nlayers && !bad; l++) {
        struct tlm_layer *L = &t->layer[l];
        rdw(fd, &L->g1e, 1);
        L->g1 = rdnew(fd, t->dim, &bad);
        rdw(fd, &L->g2e, 1);
        L->g2 = rdnew(fd, t->dim, &bad);
        for (int i = 0; i < 7 && !bad; i++) {
            struct tlm_mat *a = &L->mat[i];
            if (rdw(fd, &a->m, 4) < 0) bad = 1;
            a->words = (a->cols + 26) / 27;
#ifndef __trivm__
            a->t8 = rdmat8(fd, a->rows, a->cols, &bad);
#else
            a->w = rdnew(fd, a->rows * a->words, &bad);
#endif
        }
    }
    lseek(fd, h[18] * TLM_WBYTES, SEEK_SET);
    rdw(fd, &t->gfe, 1);
    t->gf = rdnew(fd, t->dim, &bad);
    lseek(fd, h[19] * TLM_WBYTES, SEEK_SET);
    nw = (t->dim + 26) / 27;
    t->htf = rdnew(fd, 2 * t->vocab, &bad);
#ifndef __trivm__
    if (t->hplanes <= 5) t->hq = rdhead8(fd, t->vocab, t->dim, t->hplanes, &bad);
    else t->hw = rdnew(fd, t->hplanes * t->vocab * nw, &bad);
#else
    t->hw = rdnew(fd, t->hplanes * t->vocab * nw, &bad);
#endif
    lseek(fd, h[21] * TLM_WBYTES, SEEK_SET);
    t->toff = rdnew(fd, t->ntok + 1, &bad);
    if (!bad) t->tbytes = rdtrytes(fd, t->toff[t->ntok], &bad);
    t->mg = rdnew(fd, 3 * t->nmerge, &bad);
    t->ccls = rdtrytes(fd, NCLS, &bad);
    rdw(fd, &t->nadded, 1);
    t->added = rdnew(fd, t->nadded, &bad);
    if (bad) {
        fprintf(stderr, "tlm: %s: short file or out of memory\n", path);
        close(fd);
        return -1;
    }
    /* merges: a hash table from the pair to its rank + 1 */
    t->mhsize = 1;
    while (t->mhsize < 2 * t->nmerge) t->mhsize *= 3;
    t->mh = calloc(t->mhsize, sizeof(long));
    for (long r = 0; r < t->nmerge; r++) {
        long s = hslot(t->mg[3 * r], t->mg[3 * r + 1], t->mhsize);
        while (t->mh[s]) s = (s + 1) % t->mhsize;
        t->mh[s] = r + 1;
    }
    for (long b = 0; b < 256; b++) t->byteid[b] = -1;
    for (long i = 0; i < t->ntok; i++)
        if (t->toff[i + 1] - t->toff[i] == 1) {
            long b = t->tbytes[t->toff[i]];
            if (t->byteid[b] < 0) t->byteid[b] = i;
        }
    /* state and scratch */
    {
        long big = t->ffn > t->dim ? t->ffn : t->dim, kv = t->nlayers * t->ctx * t->dim;
        t->kc = calloc(kv, sizeof(long));
        t->vc = calloc(kv, sizeof(long));
        t->x = calloc(t->dim, sizeof(long));
        t->logits = calloc(t->vocab, sizeof(long));
        t->q8 = calloc(big, sizeof(long));
        t->pl = calloc(t->aplanes * ((big + 26) / 27), sizeof(long));
        t->acc = calloc(t->vocab > big ? t->vocab : big, sizeof(long));
        t->t1 = calloc(big, sizeof(long));
        t->t2 = calloc(big > t->erow ? big : t->erow, sizeof(long));
        t->t3 = calloc(big, sizeof(long));
        t->sc = calloc(t->ctx * TLM_MAXT, sizeof(long));   /* attention scores: one row per part */
        t->sutf = calloc(2, sizeof(long));
        t->kc0 = t->kc;                /* one slot of the whole context */
        t->vc0 = t->vc;
        t->nslots = t->fit = 1;
        t->ctx0 = t->ctx;
        if (!t->kc || !t->vc || !t->x || !t->logits || !t->q8 || !t->pl || !t->acc || !t->t1 ||
            !t->t2 || !t->t3 || !t->sc || !t->mh || !t->sutf) {
            fprintf(stderr, "tlm: out of memory\n");
            close(fd);
            return -1;
        }
    }
    m->lm = t;
    tlm_threads();                     /* the pool for the matrix products (tlmpar.c) */
    for (int i = 0; i < 32 && h[32 + i] > 0; i++) m->name[i] = (char)h[32 + i];
    m->levels = t->qmax;
    m->planes = (int)t->aplanes;
    m->nlayers = 0;                    /* no TNN1 layers */
    return 0;
}

/* ---- KV cache slots ----
 * Slots that fit go into the cache load() made (no new memory); the
 * rest get blocks of their own. Each slot keeps piece()'s UTF-8 state. */
int tlm_slots(struct tlm *t, long n, long ctx)
{
    long per = t->nlayers * ctx * t->dim, fit = t->ctx0 / ctx;
    free(t->kx);
    free(t->vx);
    free(t->sutf);
    t->kx = t->vx = 0;
    t->nslots = t->ctx = t->slot = t->cp = t->need = 0;
    if (fit > n) fit = n;
    t->sutf = calloc(2 * n, sizeof(long));
    if (n > fit) {
        t->kx = calloc((n - fit) * per, sizeof(long));
        t->vx = calloc((n - fit) * per, sizeof(long));
    }
    if (!t->sutf || (n > fit && (!t->kx || !t->vx))) return -1;
    memset(t->kc0, 0, fit * per * sizeof(long));
    memset(t->vc0, 0, fit * per * sizeof(long));
    t->nslots = n;
    t->fit = fit;
    t->ctx = ctx;
    tlm_use_slot(t, 0);
    return 0;
}

void tlm_use_slot(struct tlm *t, long i)
{
    long per = t->nlayers * t->ctx * t->dim;
    t->sutf[2 * t->slot] = t->cp;
    t->sutf[2 * t->slot + 1] = t->need;
    t->slot = i;
    t->cp = t->sutf[2 * i];
    t->need = t->sutf[2 * i + 1];
    t->kc = i < t->fit ? t->kc0 + i * per : t->kx + (i - t->fit) * per;
    t->vc = i < t->fit ? t->vc0 + i * per : t->vx + (i - t->fit) * per;
}

/* ---- the tokenizer ---- */
static int cls(struct tlm *t, long c) { return c >= 0 && c < NCLS ? t->ccls[c] : 1; }

static long rank(struct tlm *t, long a, long b, long *merged)
{
    long s = hslot(a, b, t->mhsize);
    while (t->mh[s]) {
        long r = t->mh[s] - 1;
        if (t->mg[3 * r] == a && t->mg[3 * r + 1] == b) { *merged = t->mg[3 * r + 2]; return r; }
        s = (s + 1) % t->mhsize;
    }
    return -1;
}

/* BPE on the UTF-8 bytes of the code points s[0..n): appends the ids to out */
static long bpe(struct tlm *t, const long *s, long n, long *out, long k, long max)
{
    long *ids = malloc((4 * n + 1) * sizeof(long)), m = 0;
    for (long i = 0; i < n; i++) {
        long c = s[i], b[4], nb = 0;
        if (c < 0x80) b[nb++] = c;
        else if (c < 0x800) { b[nb++] = 0xC0 | (c >> 6); b[nb++] = 0x80 | (c & 0x3F); }
        else if (c < 0x10000) { b[nb++] = 0xE0 | (c >> 12); b[nb++] = 0x80 | ((c >> 6) & 0x3F); b[nb++] = 0x80 | (c & 0x3F); }
        else { b[nb++] = 0xF0 | (c >> 18); b[nb++] = 0x80 | ((c >> 12) & 0x3F); b[nb++] = 0x80 | ((c >> 6) & 0x3F); b[nb++] = 0x80 | (c & 0x3F); }
        for (long j = 0; j < nb; j++) ids[m++] = t->byteid[b[j]];
    }
    while (m > 1) {
        long best = -1, at = 0, id = 0, mid;
        for (long i = 0; i + 1 < m; i++) {
            long r = rank(t, ids[i], ids[i + 1], &mid);
            if (r >= 0 && (best < 0 || r < best)) { best = r; at = i; id = mid; }
        }
        if (best < 0) break;
        ids[at] = id;
        for (long i = at + 1; i + 1 < m; i++) ids[i] = ids[i + 1];
        m--;
    }
    for (long i = 0; i < m && k < max; i++) out[k++] = ids[i];
    free(ids);
    return k;
}

/* GPT-2's pre-tokenizer on the code points s[0..n), then BPE on each piece */
static long words(struct tlm *t, const long *s, long n, long *out, long k, long max)
{
    long i = 0;
    while (i < n) {
        long j = i;
        if (s[i] == '\'' && i + 1 < n && (s[i + 1] == 's' || s[i + 1] == 't' || s[i + 1] == 'm' || s[i + 1] == 'd'))
            j = i + 2;
        else if (s[i] == '\'' && i + 2 < n && ((s[i + 1] == 'r' && s[i + 2] == 'e') ||
                 (s[i + 1] == 'v' && s[i + 2] == 'e') || (s[i + 1] == 'l' && s[i + 2] == 'l')))
            j = i + 3;
        else {
            long q = s[i] == ' ' && i + 1 < n && cls(t, s[i + 1]) != 3 ? i + 1 : i;
            int c = cls(t, s[q]);
            if (c != 3) {
                j = q;
                while (j < n && cls(t, s[j]) == c) j++;
            } else {
                while (j < n && cls(t, s[j]) == 3) j++;
                if (j < n && j - i > 1) j--;
            }
        }
        k = bpe(t, s + i, j - i, out, k, max);
        i = j;
    }
    return k;
}

/* the string s as code points, malloc'd: on a byte machine (CHAR_BIT
 * 8) s is UTF-8 text and is decoded (a byte that starts no valid
 * sequence is a code point of its own value); on trivm each tryte of
 * s is a code point already. Their number goes to *np. */
static long *codepoints(const char *s, long *np)
{
    long n0 = strlen(s), n = 0, *cp = malloc((n0 + 1) * sizeof(long));
#if CHAR_BIT == 8
    const unsigned char *b = (const unsigned char *)s;
    for (long i = 0; i < n0;) {
        long c = b[i], len = 1, v = c;
        if (c >= 0xC2 && c < 0xE0) { len = 2; v = c - 0xC0; }
        else if (c >= 0xE0 && c < 0xF0) { len = 3; v = c - 0xE0; }
        else if (c >= 0xF0 && c < 0xF5) { len = 4; v = c - 0xF0; }
        if (len > 1) {
            long w = v;
            int ok = i + len <= n0;
            for (long j = 1; ok && j < len; j++) {
                if (b[i + j] < 0x80 || b[i + j] > 0xBF) ok = 0;
                else w = w * 64 + b[i + j] - 0x80;
            }
            if (ok) v = w;
            else { len = 1; v = c; }
        }
        cp[n++] = v;
        i += len;
    }
#else
    for (long i = 0; i < n0; i++) cp[n++] = s[i];
#endif
    *np = n;
    return cp;
}

long tlm_encode(struct tlm *t, const char *s, long *out, long max)
{
    long n, start = 0, k = 0, *cp = codepoints(s, &n);
    for (long i = 0; i <= n;) {
        long hit = -1, hl = 0;
        for (long a = 0; a < t->nadded && i < n; a++) {
            long id = t->added[a], len = t->toff[id + 1] - t->toff[id], j;
            if (len <= hl || i + len > n) continue;
            for (j = 0; j < len && cp[i + j] == t->tbytes[t->toff[id] + j]; j++) ;
            if (j == len) { hit = id; hl = len; }
        }
        if (hit < 0 && i < n) { i++; continue; }
        k = words(t, cp + start, i - start, out, k, max);
        if (hit < 0) break;
        if (k < max) out[k++] = hit;
        i += hl;
        start = i;
    }
    free(cp);
    return k;
}

/* one code point (or '?') into out at k, in this machine's string
 * form: itself on trivm, its UTF-8 bytes on a byte machine; the new k */
static long putcp(char *out, long k, long c)
{
#if CHAR_BIT == 8
    if (c < 0x80) out[k++] = (char)c;
    else if (c < 0x800) { out[k++] = (char)(0xC0 + c / 64); out[k++] = (char)(0x80 + c % 64); }
    else { out[k++] = (char)(0xE0 + c / 4096); out[k++] = (char)(0x80 + c / 64 % 64); out[k++] = (char)(0x80 + c % 64); }
#else
    out[k++] = (char)c;
#endif
    return k;
}

long tlm_piece(struct tlm *t, long tok, char *out)
{
    long k = 0, cp = t->cp, need = t->need, a = 0, b = 0;
    if (tok < t->ntok) { a = t->toff[tok]; b = t->toff[tok + 1]; }
    for (long i = a; i < b; i++) {
        long c = t->tbytes[i];
        if (need && (c & 0xC0) == 0x80) {
            cp = cp << 6 | (c & 0x3F);
            if (--need == 0) k = putcp(out, k, cp > 0 && cp <= 9841 ? cp : '?');
            continue;
        }
        if (need) { k = putcp(out, k, '?'); need = 0; }
        if (c < 0x80) k = putcp(out, k, c ? c : '?');
        else if (c >= 0xF0) { cp = c & 7; need = 3; }
        else if (c >= 0xE0) { cp = c & 15; need = 2; }
        else if (c >= 0xC0) { cp = c & 31; need = 1; }
        else k = putcp(out, k, '?');
    }
    t->cp = cp;
    t->need = need;
    out[k] = 0;
    return k;
}
