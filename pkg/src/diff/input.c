/* input.c - a file read whole and cut into lines, and which lines are
 * equal: each line gets a class, the same for lines that compare equal
 * under -b, -w and -i, so the search compares numbers (diff.h). */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <wctype.h>
#include "diff.h"

#define BINBLOCK 8192           /* a NUL in this much makes a file binary */
#define HMOD 1000000007L        /* hashes stay below this on every machine */

void *xmalloc(long n)
{
    void *p = malloc(n > 0 ? n : 1);
    if (!p) { fprintf(stderr, "diff: out of memory\n"); exit(2); }
    return p;
}

void *xrealloc(void *p, long n)
{
    p = realloc(p, n > 0 ? n : 1);
    if (!p) { fprintf(stderr, "diff: out of memory\n"); exit(2); }
    return p;
}

/* read PATH ("-": standard input) into f; a missing file (f->missing,
 * set by the caller for -N) is empty */
int readfile(struct file *f, char *path)
{
    long cap = 0, i, n, start;
    int fd = 0;
    f->buf = 0; f->size = 0; f->ln = 0; f->n = 0; f->binary = 0;
    f->isstdin = !f->missing && strcmp(path, "-") == 0;
    if (f->missing) {
        memset(&f->st, 0, sizeof f->st);
    } else {
        if (!f->isstdin && (fd = open(path, O_RDONLY)) < 0) {
            fprintf(stderr, "diff: %s: %s\n", path, strerror(errno));
            return -1;
        }
        if (fstat(fd, &f->st) < 0) memset(&f->st, 0, sizeof f->st);
        if (f->isstdin) f->st.st_mtime = time(0);
        for (;;) {
            if (f->size == cap) {
                cap = cap ? cap * 2 : 65536;
                f->buf = xrealloc(f->buf, cap);
            }
            n = read(fd, f->buf + f->size, cap - f->size);
            if (n < 0) {
                fprintf(stderr, "diff: %s: %s\n", path, strerror(errno));
                if (!f->isstdin) close(fd);
                return -1;
            }
            if (n == 0) break;
            f->size += n;
        }
        if (!f->isstdin) close(fd);
    }
    for (i = 0; i < f->size && i < BINBLOCK; i++)
        if (f->buf[i] == 0) f->binary = 1;
    for (i = n = 0; i < f->size; i++)
        if (f->buf[i] == '\n') n++;
    if (f->size > 0 && f->buf[f->size - 1] != '\n') n++;
    f->ln = xmalloc((n + 1) * sizeof *f->ln);
    for (i = start = 0; i < f->size; i++) {
        if (f->buf[i] != '\n') continue;
        f->ln[f->n].s = f->buf + start;
        f->ln[f->n].len = i - start;
        f->ln[f->n].nonl = 0;
        f->n++;
        start = i + 1;
    }
    if (start < f->size) {
        f->ln[f->n].s = f->buf + start;
        f->ln[f->n].len = f->size - start;
        f->ln[f->n].nonl = 1;
        f->n++;
    }
    return 0;
}

void freefile(struct file *f)
{
    free(f->buf);
    free(f->ln);
    f->buf = 0;
    f->ln = 0;
}

static int blank(int c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v';
}

/* a line seen through -b, -w and -i: one character at a time */
struct rd { unsigned char *p, *e; };

/* the code point at r->p (a UTF-8 sequence on a binary machine; a byte
 * that starts none stands for itself, above every code point) */
static long decode(struct rd *r)
{
    long c = *r->p++;
#ifndef __trivm__
    long n, min, i;
    if (c < 0x80) return c;
    if (c >= 0xC2 && c <= 0xDF) { n = 1; min = 0x80; c -= 0xC0; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 2; min = 0x800; c -= 0xE0; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 3; min = 0x10000; c -= 0xF0; }
    else return 0x110000 + c;
    if (r->e - r->p < n) return 0x110000 + r->p[-1];
    long v = c;
    for (i = 0; i < n; i++) {
        if (r->p[i] < 0x80 || r->p[i] > 0xBF) return 0x110000 + r->p[-1];
        v = v * 64 + (r->p[i] - 0x80);
    }
    if (v < min || v > 0x10FFFF) return 0x110000 + r->p[-1];
    r->p += n;
    return v;
#else
    return c;
#endif
}

/* the next character that counts, -1 at the end of the line */
static long next(struct rd *r)
{
    for (;;) {
        if (r->p >= r->e) return -1;
        if ((o.blanks || o.allblanks) && blank(*r->p)) {
            while (r->p < r->e && blank(*r->p)) r->p++;
            if (o.allblanks) continue;
            return r->p < r->e ? ' ' : -1;      /* -b: none at the end */
        }
        if (o.icase) return towlower(decode(r));
        return *r->p++;
    }
}

static int plain(void) { return !o.blanks && !o.allblanks && !o.icase; }

static long hashline(struct line *l)
{
    long h = l->nonl ? 7 : 3, c;
    struct rd r;
    r.p = (unsigned char *)l->s;
    r.e = r.p + l->len;
    if (plain()) {
        for (; r.p < r.e; r.p++) h = (h * 33 + *r.p + 1) % HMOD;
        return h;
    }
    while ((c = next(&r)) >= 0) h = (h * 33 + c + 1) % HMOD;
    return h;
}

static int eqline(struct line *a, struct line *b)
{
    struct rd ra, rb;
    long c;
    if (a->nonl != b->nonl) return 0;
    if (plain()) return a->len == b->len && memcmp(a->s, b->s, a->len) == 0;
    ra.p = (unsigned char *)a->s; ra.e = ra.p + a->len;
    rb.p = (unsigned char *)b->s; rb.e = rb.p + b->len;
    do {
        c = next(&ra);
        if (c != next(&rb)) return 0;
    } while (c >= 0);
    return 1;
}

/* give every line of both files its class: an open hash table of the
 * lines seen, each slot the first line of a class */
void classify(struct file *f1, struct file *f2)
{
    long total = f1->n + f2->n, size = total * 2 + 1, i, k, ncls = 0;
    struct line **slot = xmalloc(size * sizeof *slot);
    long *sh = xmalloc(size * sizeof *sh);
    for (k = 0; k < size; k++) slot[k] = 0;
    for (i = 0; i < total; i++) {
        struct line *l = i < f1->n ? &f1->ln[i] : &f2->ln[i - f1->n];
        long h = hashline(l);
        for (k = h % size; slot[k]; k = (k + 1) % size)
            if (sh[k] == h && eqline(slot[k], l)) break;
        if (!slot[k]) {
            slot[k] = l;
            sh[k] = h;
            l->cls = ncls++;
        } else
            l->cls = slot[k]->cls;
    }
    free(slot);
    free(sh);
}

int sametext(struct file *f1, struct file *f2)
{
    long i;
    if (f1->n != f2->n) return 0;
    for (i = 0; i < f1->n; i++)
        if (f1->ln[i].cls != f2->ln[i].cls) return 0;
    return 1;
}
