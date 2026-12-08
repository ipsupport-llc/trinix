/* out.c - trc's output buffer.
 *
 * Output goes through a buffer: a function body is kept until its end,
 * when the prologue (which depends on the registers the body used) can
 * be written in front of it. An unconditional jump is held back one
 * line, so a jump to the label that follows it disappears.
 */
#include "trc.h"
#include <stdarg.h>

FILE *out;
static int nlabels;
static char *ob;
static long oblen, obcap;
static int pend_jump;                 /* label of a held-back "J .Ln", or 0 */

/* a back end that builds its own representation (the binary machines'
 * IR) takes the labels and jumps of a function body instead of text */
struct out_hooks *out_hook;

static void ob_put(char *s, long n)
{
    if (oblen + n + 1 > obcap) {
        long cap = obcap ? obcap * 2 : 65536;
        while (cap < oblen + n + 1) cap *= 2;
        char *nb = malloc(cap);
        if (!nb) fatal("out of memory", 0);
        if (oblen) memcpy(nb, ob, oblen);
        free(ob);
        ob = nb;
        obcap = cap;
    }
    memcpy(ob + oblen, s, n);
    oblen += n;
}

static void flush_jump(void)
{
    char buf[32];
    if (!pend_jump) return;
    int n = be_jump_line(buf, sizeof buf, pend_jump);
    pend_jump = 0;
    ob_put(buf, n);
}

/* everything written so far, as a mark for out_since() */
long out_mark(void) { if (out_hook) return out_hook->mark(); flush_jump(); return oblen; }
int out_since(long mark) { if (out_hook) return out_hook->since(mark); return out_mark() != mark; }

/* drop what was written since mark (a branch that never runs) */
void out_cut(long mark)
{
    if (out_hook) { out_hook->cut(mark); return; }
    pend_jump = 0;
    if (mark <= oblen) oblen = mark;
}

/* write the buffer to the output file */
void out_flush(void)
{
    flush_jump();
    if (oblen) fwrite(ob, 1, oblen, out);
    oblen = 0;
}

/* take the buffered text (a function body) out of the buffer */
char *out_take(long *n)
{
    flush_jump();
    char *s = malloc(oblen + 1);
    if (!s) fatal("out of memory", 0);
    memcpy(s, ob, oblen);
    s[oblen] = 0;
    *n = oblen;
    oblen = 0;
    return s;
}

static void vline(char *indent, char *fmt, va_list ap)
{
    char buf[1024];
    long k = (long)strlen(indent);
    memcpy(buf, indent, k);
    int n = vsnprintf(buf + k, sizeof buf - k - 1, fmt, ap);
    if (n < 0) n = 0;
    if (n > (int)(sizeof buf - k - 2)) n = (int)(sizeof buf - k - 2);
    buf[k + n] = '\n';
    ob_put(buf, k + n + 1);
}

/* a raw line (labels, data) */
void outf(char *fmt, ...)
{
    va_list ap;
    flush_jump();
    va_start(ap, fmt);
    vline("", fmt, ap);
    va_end(ap);
}

void emit(char *fmt, ...)
{
    va_list ap;
    flush_jump();
    va_start(ap, fmt);
    vline("        ", fmt, ap);
    va_end(ap);
}

void emit_jump(int l)
{
    if (out_hook) { out_hook->jump(l); return; }
    flush_jump();
    pend_jump = l;
}

int new_label(void) { return ++nlabels; }
void label(int n)
{
    if (out_hook) { out_hook->label(n); return; }
    if (pend_jump == n) pend_jump = 0;
    flush_jump();
    char buf[32];
    ob_put(buf, snprintf(buf, sizeof buf, ".L%d:\n", n));
}

/* a goto's label ("name:") */
void named_label(char *name)
{
    if (out_hook) { out_hook->named(name); return; }
    outf("%s:", name);
}
