#ifndef _TYTEXT_H
#define _TYTEXT_H
/* Internal text helpers shared by the Tryton compiler and runtime.
 * A cursor stays on a code point boundary. Spans use native char units. */
#ifdef __trivm__
#define ty_textwidth(s) (1L)
#define ty_textpoint(s) ((long)(unsigned char)*(s))
#define ty_textprev(s) ((s) - 1)
#define ty_textput(s, c) (*(s) = (char)(c), 1L)
#define ty_textcount(s, n) (n)
#define ty_textcheck(s) (s)
#else
static long ty_utf8width(unsigned char c)
{
    if (c < 0x80) return 1;
    if (c < 0xc2) return 0;
    if (c < 0xe0) return 2;
    if (c < 0xf0) return 3;
    if (c < 0xf5) return 4;
    return 0;
}

static int ty_utf8tail(unsigned char lead, unsigned char c, long i)
{
    if (c < 0x80 || c > 0xbf) return 0;
    if (i != 1) return 1;
    if (lead == 0xe0) return c >= 0xa0;
    if (lead == 0xed) return c <= 0x9f;
    if (lead == 0xf0) return c >= 0x90;
    if (lead == 0xf4) return c <= 0x8f;
    return 1;
}

/* At NUL or on malformed input, advance one byte. Raw terminal input
 * can reach these cursor helpers before being formed into a str. */
static long ty_textwidth(const char *s)
{
    unsigned char c = (unsigned char)*s;
    if (c < 0x80) return 1;
    long n = ty_utf8width(c);
    for (long i = 1; i < n; i++)
        if (!ty_utf8tail(c, (unsigned char)s[i], i)) return 1;
    return n ? n : 1;
}

static long ty_textpoint(const char *s)
{
    unsigned char lead = (unsigned char)*s;
    if (lead < 0x80) return lead;
    long n = ty_textwidth(s);
    long c = n == 2 ? lead - 0xc0 : n == 3 ? lead - 0xe0 : n == 4 ? lead - 0xf0 : lead;
    for (long i = 1; i < n; i++) c = c * 64 + (unsigned char)s[i] - 0x80;
    return c;
}

/* The string is valid UTF-8 and s is past its first character. */
static char *ty_textprev(char *s)
{
    do { s--; } while (((unsigned char)*s & 0xc0) == 0x80);
    return s;
}

static long ty_textput(char *s, long c)
{
    if (c < 0x80) { s[0] = (char)c; return 1; }
    if (c < 0x800) {
        s[0] = (char)(0xc0 + c / 64);
        s[1] = (char)(0x80 + c % 64);
        return 2;
    }
    long n = 3;
    if (c >= 0x10000) {
        s[0] = (char)(0xf0 + c / 262144);
        s++;
        n++;
    }
    s[0] = (char)((n == 3 ? 0xe0 : 0x80) + c / 4096 % 64);
    s[1] = (char)(0x80 + c / 64 % 64);
    s[2] = (char)(0x80 + c % 64);
    return n;
}

long ty_textcount(const char *s, long n);
char *ty_textcheck(char *s);
#endif
#endif
