/* tyio.c - the files of socket.makefile() (os/include/tryton.h,
 * docs/TRYTON-NET.md), and the methods of open()'s files, whose disk
 * side is os/lib/tyfile.c: buffered reads and writes over a socket's bytes,
 * plain or TLS. Modes "rb", "wb", "rwb" read and write bytes; "r", "w",
 * "rw" read and write str as UTF-8, with universal newlines on input
 * ("\r\n" and "\r" read as "\n"), as CPython's TextIOWrapper does.
 * read(n) returns n bytes (or characters) unless the stream ends first;
 * writes are buffered until flush() or close(). */
#include <stdlib.h>
#include <string.h>
#include <tryton.h>
#include <tytext.h>

#define BUFSZ 8192

/* text and buffers: never scanned by the collector */
static void *nalloc(long n) { return ty_gcleaf(n); }

TyFile *ty_makefile(TySock *s, long mode)
{
    if (!s) ty_fatal("UnboundLocalError", "a socket variable is used before it is assigned");
    TyFile *f = ty_gcalloc(sizeof(TyFile));
    memset(f, 0, sizeof *f);
    f->s = s;
    f->mode = mode;
    s->refs++;
    return f;
}

/* ValueError on a closed file, UnsupportedOperation on the wrong mode */
static void can(TyFile *f, long m, char *op)
{
    if (!f) ty_fatal("UnboundLocalError", "a file variable is used before it is assigned");
    if (f->closed) {
        if (f->mode & TY_FTEXT) ty_fail("ValueError", "I/O operation on closed file.");
        char *msg = nalloc(strlen(op) + 20);
        strcpy(msg, op);
        strcat(msg, " of closed file");
        ty_fail("ValueError", msg);
    }
    if (!(f->mode & m)) {
        if (f->mode & TY_FTEXT) ty_fail("UnsupportedOperation", m == TY_FREAD ? "not readable" : "not writable");
        ty_fail("UnsupportedOperation", m == TY_FREAD ? "read" : "write");
    }
}

/* the bytes in the read buffer, after reading more if it is empty; 0 at
 * the end of the stream */
long ty_iofill(TyFile *f)
{
    if (f->rpos < f->rlen) return f->rlen - f->rpos;
    if (f->eof) return 0;
    if (f->fp) return ty_ffill(f);
    if (!f->rb) f->rb = nalloc(BUFSZ);
    f->rpos = f->rlen = 0;
    f->rlen = ty_sread(f->s, f->rb, BUFSZ);
    if (!f->rlen) f->eof = 1;
    return f->rlen;
}

/* a growing byte string */
typedef struct Acc { unsigned char *v; long n, cap; } Acc;

static void put(Acc *a, unsigned char *p, long n)
{
    if (a->n + n > a->cap) {
        long cap = a->cap ? a->cap * 2 : 256;
        while (cap < a->n + n) cap *= 2;
        unsigned char *v = nalloc(cap);
        if (a->n) memcpy(v, a->v, a->n);
        a->v = v;
        a->cap = cap;
    }
    memcpy(a->v + a->n, p, n);
    a->n += n;
}

static TyBytes *done(Acc *a)
{
    TyBytes *b = ty_bnew(a->n);
    if (a->n) memcpy(b->v, a->v, a->n);
    return b;
}

/* n bytes, or all to the end when n < 0 */
static TyBytes *readbytes(TyFile *f, long n)
{
    Acc a;
    memset(&a, 0, sizeof a);
    while (n < 0 || a.n < n) {
        long k = ty_iofill(f);
        if (!k) break;
        if (n >= 0 && k > n - a.n) k = n - a.n;
        put(&a, f->rb + f->rpos, k);
        f->rpos += k;
    }
    return done(&a);
}

TyBytes *ty_ioread(TyFile *f, long n)
{
    can(f, TY_FREAD, "read");
    return readbytes(f, n);
}

TyBytes *ty_ioreadline(TyFile *f)
{
    can(f, TY_FREAD, "readline");
    Acc a;
    memset(&a, 0, sizeof a);
    while (ty_iofill(f)) {
        unsigned char *p = f->rb + f->rpos, *nl = memchr(p, '\n', f->rlen - f->rpos);
        long k = nl ? nl - p + 1 : f->rlen - f->rpos;
        put(&a, p, k);
        f->rpos += k;
        if (nl) break;
    }
    return done(&a);
}

/* the next byte, or -1 at the end; peek leaves it in the buffer */
static long byte(TyFile *f, long peek)
{
    if (!ty_iofill(f)) return -1;
    long c = f->rb[f->rpos];
    if (!peek) f->rpos++;
    return c;
}

#ifdef __trivm__
/* text: bytes with "\r\n" and "\r" made "\n", decoded as UTF-8. n
 * characters (n < 0: to the end), or one line */
static char *readtext(TyFile *f, long n, long line)
{
    Acc a;
    long chars = 0;
    memset(&a, 0, sizeof a);
    for (;;) {
        long c = byte(f, 1);
        if (c < 0) break;
        if (n >= 0 && chars == n && (c & 192) != 128) break;      /* a whole last character */
        f->rpos++;
        if (c == '\r') {
            if (byte(f, 1) == '\n') f->rpos++;
            c = '\n';
        }
        unsigned char b = (unsigned char)c;
        put(&a, &b, 1);
        if ((c & 192) != 128) chars++;
        if (line && c == '\n') break;
    }
    return ty_bdecode(done(&a), "utf-8");
}

#else
/* Read whole code points, including when a buffer ends mid-sequence.
 * Treat CR as a newline only at a code point boundary. */
static char *readtext(TyFile *f, long n, long line)
{
    Acc a;
    memset(&a, 0, sizeof a);
    for (long chars = 0; n < 0 || chars < n; chars++) {
        long c = byte(f, 0);
        if (c < 0) break;
        if (c == '\r') {
            if (byte(f, 1) == '\n') f->rpos++;
            c = '\n';
        }
        unsigned char b[4];
        b[0] = (unsigned char)c;
        long len = 1;
        if (c >= 0x80) {
            long width = ty_utf8width(b[0]);
            if (!width) return ty_bdecode(ty_blit((char *)b, 1), "utf-8");
            while (len < width) {
                long d = byte(f, 0);
                if (d < 0) return ty_bdecode(ty_blit((char *)b, len), "utf-8");
                b[len] = (unsigned char)d;
                if (!ty_utf8tail(b[0], b[len], len))
                    return ty_bdecode(ty_blit((char *)b, len + 1), "utf-8");
                len++;
            }
        }
        if (!c) ty_fatal("ValueError", "read(): NUL, which a Tryton str cannot hold");
        put(&a, b, len);
        if (line && c == '\n') break;
    }
    unsigned char nul = 0;
    put(&a, &nul, 1);
    return (char *)a.v;
}

#endif

char *ty_iotread(TyFile *f, long n)
{
    can(f, TY_FREAD, "read");
#ifdef __trivm__
    if (f->fp) return ty_ftext(f, n, 0);
#endif
    return readtext(f, n, 0);
}

char *ty_iotreadline(TyFile *f)
{
    can(f, TY_FREAD, "readline");
#ifdef __trivm__
    if (f->fp) return ty_ftext(f, -1, 1);
#endif
    return readtext(f, -1, 1);
}

/* f.readlines() */
TyList *ty_ioreadlines(TyFile *f)
{
    TyList *l = ty_lnew(0);
    for (;;) {
        long v = f->mode & TY_FTEXT ? (long)ty_iotreadline(f) : (long)ty_ioreadline(f);
        if (f->mode & TY_FTEXT ? !*(char *)v : !((TyBytes *)v)->len) return l;
        ty_lappend(l, v);
    }
}

static void wbuf(TyFile *f, unsigned char *p, long n)
{
    if (!f->wb) f->wb = nalloc(BUFSZ);
    while (n > 0) {
        long k = BUFSZ - f->wlen;
        if (k > n) k = n;
        memcpy(f->wb + f->wlen, p, k);
        f->wlen += k;
        p += k;
        n -= k;
        if (f->wlen == BUFSZ) ty_ioflush(f);
    }
}

long ty_iowrite(TyFile *f, TyBytes *b)
{
    can(f, TY_FWRITE, "write");
    if (f->fp) { ty_fput(f, (char *)b->v, b->len); return b->len; }
    wbuf(f, b->v, b->len);
    return b->len;
}

long ty_iotwrite(TyFile *f, char *s)
{
    can(f, TY_FWRITE, "write");
    if (f->fp) { ty_fput(f, s, strlen(s)); return ty_slen(s); }
#ifdef __trivm__
    TyBytes *b = ty_sencode(s, "utf-8");
    wbuf(f, b->v, b->len);
#else
    wbuf(f, (unsigned char *)s, strlen(s));
#endif
    return ty_slen(s);
}

long ty_ioflush(TyFile *f)
{
    if (!f) ty_fatal("UnboundLocalError", "a file variable is used before it is assigned");
    if (f->closed) ty_fail("ValueError", f->mode & TY_FTEXT ? "I/O operation on closed file." : "flush of closed file");
    if (f->fp) return ty_fflush(f);
    if (f->wlen) {
        long n = f->wlen;
        f->wlen = 0;
        ty_swriteall(f->s, f->wb, n);
    }
    return 0;
}

/* the socket closes when it was closed and this was its last file */
long ty_ioclose(TyFile *f)
{
    if (!f || f->closed) return 0;
    if (f->fp) return ty_fclose(f);
    TyTry t;
    ty_push(&t);
    if (!setjmp(t.jb)) {
        if (f->wlen) ty_ioflush(f);
        ty_pop(&t);
    } else {
        f->wlen = 0;
        ty_ioclose(f);
        ty_raise(ty_cur);
    }
    f->closed = 1;
    f->s->refs--;
    if (f->s->closing && !f->s->refs) ty_sclose(f->s);
    return 0;
}
