#include "t.h"

/* The liveness allocator (trivm/alloc.c) and locals whose address
 * escapes: a first character read through an int*, a block size
 * written through a long* by a reader callback reached through a
 * function pointer, and reader state in a struct the callback fills
 * (the shape of Lua's luaL_loadfilex, getF and luaZ_fill). Escaped
 * slots must stay in memory while the plain locals around them are
 * promoted; the checksums catch a slot that went to a register the
 * callback cannot reach. */

struct src {
    int n;             /* pre-read chars in buf */
    int pos;           /* read position in text */
    char buf[8];
    char tail[4];      /* chars cut at the end of a block */
    int tn;            /* how many tail chars are pending */
};

static char text[] = "-- a comment line\nprint(7) and then some more text\n";

static int nextch(struct src *s)
{
    return text[s->pos] ? (unsigned char)text[s->pos++] : -1;
}

/* the first character, after an optional first line starting with
 * '-'; writes it through cp, returns 1 when a line was skipped */
static int first(struct src *s, int *cp)
{
    int c = *cp = nextch(s);
    if (c == '-') {
        do { c = nextch(s); } while (c != -1 && c != '\n');
        *cp = nextch(s);
        return 1;
    }
    return 0;
}

typedef char *(*reader)(void *ud, long *size);

static char *getblock(void *ud, long *size)
{
    struct src *s = (struct src *)ud;
    long k = 0;
    int c;
    if (s->n > 0) { *size = s->n; s->n = 0; return s->buf; }
    while (s->tn > 0 && k < 8) {          /* a cut character first */
        s->buf[k++] = s->tail[0];
        s->tail[0] = s->tail[1]; s->tail[1] = s->tail[2]; s->tail[2] = s->tail[3];
        s->tn--;
    }
    while (k < 8 && (c = nextch(s)) != -1) s->buf[k++] = (char)c;
    if (k == 8 && (c = nextch(s)) != -1) { s->tail[0] = (char)c; s->tn = 1; }   /* one cut at the end */
    *size = k;
    return k ? s->buf : (char *)0;
}

static int fill(reader r, void *ud, long *left, char **p)
{
    long size;
    char *b = r(ud, &size);
    if (!b || size == 0) return -1;
    *left = size - 1;
    *p = b + 1;
    return (unsigned char)b[0];
}

static void bump(int *x, int d) { *x += d; }

static long run(void)
{
    struct src s;
    int c, x = 0;
    long left = 0, sum = 0, count = 0;
    char *p = 0;
    int ch, i;
    s.n = 0; s.pos = 0; s.tn = 0;
    s.tail[0] = s.tail[1] = s.tail[2] = s.tail[3] = 0;
    if (first(&s, &c)) s.buf[s.n++] = '\n';
    if (c != -1) s.buf[s.n++] = (char)c;
    for (i = 0; i < 5; i++) bump(&x, i * 3 + 1);
    ch = fill(getblock, &s, &left, &p);
    while (ch != -1) {
        putchar(ch);
        sum = (sum * 3 + ch) % 1000003;
        count++;
        if (left > 0) { left--; ch = (unsigned char)*p++; }
        else ch = fill(getblock, &s, &left, &p);
    }
    show("count", count);
    show("x", x);
    return sum;
}

int main(void)
{
    show("sum", run());
    show("again", run());
    return 0;
}
