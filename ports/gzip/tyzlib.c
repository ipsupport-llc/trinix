/* tyzlib.c - Tryton's zlib module (docs/TRYTON-LIB.md "zlib") on this
 * port's zlib 1.3.1: compress() and decompress() in one call, and a
 * decompressobj() for a stream whose end inside a larger buffer must be
 * found (git's packfiles). In libz.a, which ty links when a program
 * imports zlib. A decompress object is a GC block with a finalizer:
 * inflateEnd gives its window back. */
#include <string.h>
#include <stdio.h>
#include <tryton.h>
#include "zlib.h"

struct TyZobj { z_stream s; long eof; TyBytes *unused; };

static void zdie(int r, char *what, char *detail)
{
    /* a GC leaf: the exception keeps e->str as this pointer (ty_fail's
     * "s"), so a stack buffer would dangle past the raise */
    char *m = ty_gcleaf(200);
    sprintf(m, "Error %d while %s: %s", r, what, detail);
    ty_fail("error", m);
}

/* zlib.compress(data, level): the zlib stream of data at level (CPython's
 * -1 for Z_DEFAULT_COMPRESSION) */
TyBytes *ty_zcomp(TyBytes *data, long level)
{
    if (level < -1 || level > 9)
        ty_fail("error", "Bad compression level");
    /* compressBound(): n + n/2^12 + n/2^14 + n/2^25 + 13 (this port has no
     * compress.c, deflate is called directly) */
    uLong n = data->len + (data->len >> 12) + (data->len >> 14) +
        (data->len >> 25) + 13;
    TyBytes *out = ty_bnew(n);
    z_stream s;
    memset(&s, 0, sizeof s);
    if (deflateInit(&s, (int)level) != Z_OK)
        ty_fail("error", "Error while compressing data");
    s.next_in = data->v;
    s.avail_in = data->len;
    s.next_out = out->v;
    s.avail_out = n;
    int r = deflate(&s, Z_FINISH);
    out->len = (long)(s.next_out - out->v);
    deflateEnd(&s);
    if (r != Z_STREAM_END) {
        char *d = zError(r);
        zdie(r, "compressing data", d);
        return 0;
    }
    return out;
}

/* zlib.decompress(data): the stream's contents, the buffer grown as the
 * length is learned */
TyBytes *ty_zdecomp(TyBytes *data)
{
    z_stream s;
    memset(&s, 0, sizeof s);
    if (inflateInit(&s) != Z_OK)
        ty_fail("error", "Error while decompressing data");
    long cap = data->len * 3 + 64;
    TyBytes *out = ty_bnew(cap);
    s.next_in = data->v;
    s.avail_in = data->len;
    s.next_out = out->v;
    s.avail_out = cap;
    int r = Z_OK;
    while (r == Z_OK) {
        if (s.avail_out == 0) {
            TyBytes *bigger = ty_bnew(cap * 2);
            memcpy(bigger->v, out->v, cap);
            s.next_out = bigger->v + cap;
            s.avail_out = cap;
            out = bigger;
            cap *= 2;
        }
        r = inflate(&s, Z_NO_FLUSH);
        if (s.avail_out != 0) break;
    }
    out->len = (long)(s.next_out - out->v);
    if (r != Z_STREAM_END) {
        char *d = r == Z_OK || r == Z_BUF_ERROR
            ? "incomplete or truncated stream" : (s.msg ? s.msg : zError(r));
        inflateEnd(&s);
        zdie(r == Z_OK || r == Z_BUF_ERROR ? -5 : r, "decompressing data", d);
        return 0;
    }
    inflateEnd(&s);
    return out;
}

static void zfin(void *p)
{
    TyZobj *z = p;
    inflateEnd(&z->s);
}

/* zlib.decompressobj(): an inflater that takes the input in pieces and
 * tells where the stream ended (unused_data, eof), for reading the zlib
 * members packed one after another in a packfile */
TyZobj *ty_znew(void)
{
    TyZobj *z = ty_gcfin(sizeof(TyZobj), zfin);
    memset(&z->s, 0, sizeof z->s);
    z->eof = 0;
    z->unused = ty_bnew(0);
    if (inflateInit(&z->s) != Z_OK)
        ty_fail("error", "Error while decompressing data");
    return z;
}

/* .decompress(data): all output this input produces */
TyBytes *ty_zdo(TyZobj *z, TyBytes *data)
{
    if (z->eof) {
        z->unused = ty_bcat(z->unused, data);
        return ty_bnew(0);
    }
    z->s.next_in = data->v;
    z->s.avail_in = data->len;
    TyBytes *out = ty_bnew(0);
    int r = Z_OK;
    while (r == Z_OK) {
        TyBytes *part = ty_bnew(8192);
        z->s.next_out = part->v;
        z->s.avail_out = 8192;
        r = inflate(&z->s, Z_NO_FLUSH);
        part->len = 8192 - z->s.avail_out;
        out = ty_bcat(out, part);
        if (z->s.avail_out != 0) break;
    }
    if (r == Z_STREAM_END) {
        z->eof = 1;
        z->unused = ty_blit((char *)z->s.next_in, z->s.avail_in);
        inflateEnd(&z->s);
        memset(&z->s, 0, sizeof z->s);
    } else if (r != Z_OK && r != Z_BUF_ERROR) {
        char *d = z->s.msg ? z->s.msg : zError(r);
        zdie(r, "decompressing data", d);
        return 0;
    }
    return out;
}

TyBytes *ty_zunused(TyZobj *z) { return z->unused; }
long ty_zeof(TyZobj *z) { return z->eof; }
