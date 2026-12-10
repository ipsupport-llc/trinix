/* tyfile.c - the files of open() (os/include/tryton.h,
 * docs/TRYTON-LIB.md). A file is a TyFile with fp set (a stdio stream);
 * tyio.c's read and write functions come here for it. A trinix file
 * holds UTF-8 text or raw bytes on riscv64, and holds trytes on trivm:
 *  - text ("r", "w", "a"): one code point per tryte, as every trinix
 *    tool writes text; reads use universal newlines ("\r\n" and "\r"
 *    become "\n"). A tryte that no str can hold (NUL, negative) stops
 *    the program.
 *  - bytes ("rb", "wb", "ab"): one byte (0..255) per tryte, as gzip,
 *    tar, sockets and `tfs putb` have them. Reading a tryte outside
 *    0..255 (a program, text beyond Latin-1) stops the program: its
 *    bytes are the byte view, tryton.tbytes_read().
 * A file that is collected while open is closed (and flushed); at exit
 * stdio flushes what is still open, as CPython does. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <tbytes.h>
#include <tryton.h>

#define BUFSZ 8192

static void filefin(void *p)
{
    TyFile *f = p;
    if (f->fp && !f->closed) fclose(f->fp);
    f->closed = 1;
}

/* open(path, mode): fmode is stdio's, mode TY_FREAD | TY_FWRITE (|
 * TY_FTEXT) */
TyFile *ty_open(char *path, char *fmode, long mode)
{
    struct stat st;
    if (!stat(path, &st) && S_ISDIR(st.st_mode)) ty_raise(ty_oserror(EISDIR, path));
    FILE *fp = fopen(path, fmode);
    if (!fp) ty_raise(ty_oserror(errno, path));
    TyFile *f = ty_gcfin(sizeof(TyFile), filefin);
    f->fp = fp;
    f->mode = mode;
    return f;
}

/* sys.stdout and sys.stderr: text files on stdio's streams */
static TyFile *stdf[3];          /* bss: roots */

TyFile *ty_stdfile(long fd)
{
    if (!stdf[fd]) {
        stdf[fd] = ty_gcalloc(sizeof(TyFile));
        stdf[fd]->fp = fd == 1 ? stdout : stderr;
        stdf[fd]->mode = TY_FWRITE | TY_FTEXT;
    }
    return stdf[fd];
}

static void ioerr(void) { ty_raise(ty_oserror(errno ? errno : EIO, 0)); }

/* the read buffer refilled with trytes; a file of bytes checks them */
long ty_ffill(TyFile *f)
{
    char *b;
    if (!f->rb) f->rb = ty_gcleaf(BUFSZ);
    b = (char *)f->rb;
    f->rpos = 0;
    f->rlen = (long)fread(b, 1, BUFSZ, f->fp);
    if (f->rlen <= 0) {
        f->rlen = 0;
        if (ferror(f->fp)) ioerr();
        f->eof = 1;
        return 0;
    }
#ifdef __trivm__
    if (!(f->mode & TY_FTEXT))
        for (long i = 0; i < f->rlen; i++)
            if (b[i] < 0 || b[i] > 255)
                ty_fatal("ValueError", "read(): a file opened 'rb' holds a tryte outside 0..255 (text or a program): "
                         "its bytes are tryton.tbytes_read(path)");
#endif
    return f->rlen;
}

#ifdef __trivm__
/* text: n characters (n < 0: to the end), or one line */
char *ty_ftext(TyFile *f, long n, long line)
{
    long cap = 256, k = 0;
    char *s = ty_gcleaf(cap);
    for (;;) {
        if (n >= 0 && k == n) break;
        if (f->rpos >= f->rlen && !ty_iofill(f)) break;
        long c = ((char *)f->rb)[f->rpos++];
        if (c <= 0) ty_fatal("ValueError", "read(): the text file holds a NUL or a negative tryte, which a str cannot hold");
        if (c == '\r') {
            if (f->rpos < f->rlen || ty_iofill(f))
                if (((char *)f->rb)[f->rpos] == '\n') f->rpos++;
            c = '\n';
        }
        if (k + 2 > cap) {
            char *t = ty_gcleaf(cap * 2);
            memcpy(t, s, k);
            s = t;
            cap *= 2;
        }
        s[k++] = (char)c;
        if (line && c == '\n') break;
    }
    s[k] = 0;
    return s;
}

#endif

/* Native text units or bytes. */
void ty_fput(TyFile *f, char *p, long n)
{
    if (n && fwrite(p, 1, n, f->fp) != (size_t)n) ioerr();
}

long ty_fflush(TyFile *f)
{
    if (fflush(f->fp)) ioerr();
    return 0;
}

long ty_fclose(TyFile *f)
{
    if (f->closed) return 0;
    f->closed = 1;
    if (fclose(f->fp)) ioerr();
    return 0;
}

/* tryton.tbytes_read(path), tbytes_write(path, b): a file's byte view
 * (<tbytes.h>): UTF-8 for code points, four bytes for a negative tryte.
 * It is what CPython reads with "rb" from the same text on the host. */
TyBytes *ty_tbread(char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) ty_raise(ty_oserror(errno, path));
    struct tbstate s;
    long n = 0, cap = 4096;
    unsigned char *v = ty_gcleaf(cap);
    memset(&s, 0, sizeof s);
    for (;;) {
        if (cap - n < 1024) {
            unsigned char *t = ty_gcleaf(cap * 2);
            memcpy(t, v, n);
            v = t;
            cap *= 2;
        }
        long k = tb_read(fp, v + n, cap - n, &s);
        if (k <= 0) break;
        n += k;
    }
    int bad = ferror(fp);
    fclose(fp);
    if (bad) ioerr();
    TyBytes *b = ty_bnew(n);
    memcpy(b->v, v, n);
    return b;
}

long ty_tbwrite(char *path, TyBytes *b)
{
    FILE *fp = fopen(path, "w");
    if (!fp) ty_raise(ty_oserror(errno, path));
    struct tbstate s;
    memset(&s, 0, sizeof s);
    long r = tb_write(fp, b->v, b->len, &s);
    if (r >= 0) r = tb_flush(fp, &s);
    if (fclose(fp) || r < 0) ioerr();
    return 0;
}
