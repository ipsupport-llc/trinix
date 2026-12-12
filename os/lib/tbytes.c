/* tbytes.c - the byte view of a tryte file (see <tbytes.h>). On a byte
 * machine a file already is bytes, and the view is the identity. */
#pragma trc byte_char
#include <tbytes.h>
#include <string.h>

int tb_encode(long t, unsigned char *b)
{
#ifndef __trivm__
    b[0] = (unsigned char)t;                  /* a byte machine: a byte is itself */
    return 1;
#endif
    long c = t < 0 ? 0x10000 - t : t;
    if (c < 0x80) { b[0] = c; return 1; }
    if (c < 0x800) { b[0] = 0xC0 + c / 64; b[1] = 0x80 + c % 64; return 2; }
    if (c < 0x10000) {
        b[0] = 0xE0 + c / 4096;
        b[1] = 0x80 + c / 64 % 64;
        b[2] = 0x80 + c % 64;
        return 3;
    }
    b[0] = 0xF0 + c / 262144;
    b[1] = 0x80 + c / 4096 % 64;
    b[2] = 0x80 + c / 64 % 64;
    b[3] = 0x80 + c % 64;
    return 4;
}

/* the sequence at b (n bytes): its length and *t; 0 when it might
 * continue past n; -1 when b[0] starts no valid sequence */
int tb_decode(const unsigned char *b, int n, long *t)
{
    if (!n) return 0;
#ifndef __trivm__
    *t = b[0];
    return 1;
#endif
    int c = b[0], len, i;
    long v;
    if (c < 0x80) { *t = c; return 1; }
    if (c >= 0xC2 && c < 0xE0) { len = 2; v = c - 0xC0; }
    else if (c >= 0xE0 && c < 0xF0) { len = 3; v = c - 0xE0; }
    else if (c == 0xF0) { len = 4; v = 0; }
    else return -1;
    for (i = 1; i < len; i++) {
        if (i >= n) return 0;
        if (b[i] < 0x80 || b[i] > 0xBF) return -1;
        v = v * 64 + b[i] - 0x80;
    }
    if (len == 3 && v < 0x800) return -1;                     /* overlong */
    if (len == 3 && v > 9841) return -1;                      /* no tryte */
    if (len == 4) {
        if (v <= 0x10000 || v > 0x10000 + 9841) return -1;
        v = 0x10000 - v;
    }
    *t = v;
    return len;
}

long tb_read(FILE *f, unsigned char *buf, long n, struct tbstate *s)
{
#ifndef __trivm__
    (void)s;
    return (long)fread(buf, 1, n, f);         /* a byte machine: the view is the file */
#endif
    char t[729];
    long got = 0;
    while (got < n) {
        if (s->n) {                                   /* bytes left from a tryte */
            long k = s->n < n - got ? s->n : n - got;
            memcpy(buf + got, s->b, k);
            memmove(s->b, s->b + k, s->n - k);
            s->n -= k;
            got += k;
            continue;
        }
        long want = (n - got) / 4;                    /* whole trytes surely fit */
        if (want > (long)sizeof t) want = sizeof t;
        if (want < 1) want = 1;
        long k = (long)fread(t, 1, want, f);
        if (k <= 0) break;
        for (long i = 0; i < k; i++) {
            long c = t[i];
            if (c >= 0 && c < 0x80) { buf[got++] = c; continue; }      /* ASCII: itself */
            if (c >= 0x80 && c < 0x800 && got + 2 <= n) {             /* two bytes */
                buf[got++] = 0xC0 + c / 64;
                buf[got++] = 0x80 + c % 64;
                continue;
            }
            unsigned char e[4];
            int m = tb_encode(c, e);
            if (got + m <= n) { memcpy(buf + got, e, m); got += m; }
            else { memcpy(s->b, e, m); s->n = m; }
        }
    }
    return got;
}

long tb_write(FILE *f, const unsigned char *buf, long n, struct tbstate *s)
{
#ifndef __trivm__
    (void)s;
    return (long)fwrite(buf, 1, n, f) == n ? n : -1;
#endif
    unsigned char b[8];
    char out[729];
    long i = 0, k = 0;
    while (i < n || s->n) {
        if (!s->n) {                                  /* the common cases, straight from buf */
            int c = buf[i];
            if (c < 0x80) { out[k++] = (char)c; i++; goto next; }
            if (c >= 0xC2 && c < 0xE0 && i + 1 < n && buf[i + 1] >= 0x80 && buf[i + 1] < 0xC0) {
                out[k++] = (char)((c - 0xC0) * 64 + buf[i + 1] - 0x80);
                i += 2;
                goto next;
            }
        }
        {
            int have = s->n;
            long t;
            memcpy(b, s->b, have);
            while (have < 4 && i < n) b[have++] = buf[i++];
            int len = tb_decode(b, have, &t);
            if (len == 0) {                           /* wait for more bytes */
                if (i < n) continue;
                memcpy(s->b, b, have);
                s->n = have;
                break;
            }
            if (len < 0) { t = b[0]; len = 1; }
            out[k++] = (char)t;
            s->n = have - len;
            memcpy(s->b, b + len, s->n);
            if (i >= n && s->n && tb_decode(s->b, s->n, &t) == 0) break;
        }
    next:
        if (k == (long)sizeof out) {
            if ((long)fwrite(out, 1, k, f) != k) return -1;
            k = 0;
        }
    }
    if (k && (long)fwrite(out, 1, k, f) != k) return -1;
    return n;
}

int tb_flush(FILE *f, struct tbstate *s)
{
    for (int i = 0; i < s->n; i++) putc((char)s->b[i], f);
    s->n = 0;
    return ferror(f) ? -1 : 0;
}
