/* tylib.c - the library modules of Tryton (os/include/tryton.h,
 * docs/TRYTON.md): open(path).read(), sys.stdin, and tnn, the bindings to libtnn
 * (<tnn.h>). Each function checks what Python's reference
 * (tests/ty/tnn.py) checks and fails the same way. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <tnn.h>
#include <tryton.h>
#include <tytext.h>

static char *msg2(char *a, char *b, char *c)
{
    char *m = ty_gcleaf(strlen(a) + strlen(b) + strlen(c) + 1);
    strcpy(m, a);
    strcat(m, b);
    strcat(m, c);
    return m;
}

/* the rest of f as text; with uni, Python's universal newlines (\r\n
 * and \r read as \n), as open() does (CPython's sys.stdin keeps \r).
 * path is for the messages */
static char *readall(FILE *f, char *path, int uni)
{
    long cap = 4096, n = 0;
    char *s = ty_gcleaf(cap);
    int c, cr = 0;
    while (s && (c = getc(f)) != EOF) {
        if (c == 0) ty_fatal("ValueError", msg2("read(): ", path, " contains NUL, which a Tryton str cannot hold"));
        if (uni) {
            if (c == '\n' && cr) { cr = 0; continue; }
            cr = c == '\r';
            if (cr) c = '\n';
        }
        if (n + 2 > cap) {
            char *t = ty_gcleaf(cap * 2);
            if (t) memcpy(t, s, n);
            s = t;
            cap *= 2;
        }
        if (s) s[n++] = (char)c;
    }
    if (!s) ty_fatal("MemoryError", "out of memory");
    s[n] = 0;
    return s;
}

/* open(path).read() */
char *ty_fread(char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) ty_raise(ty_oserror(errno, path));
    char *s = readall(f, path, 1);
    fclose(f);
    return ty_textcheck(s);
}

/* sys.stdin.read(), sys.stdin.isatty() */
char *ty_stdin_read(void) { return ty_textcheck(readall(stdin, "<stdin>", 0)); }

long ty_stdin_isatty(void) { return isatty(0) != 0; }

/* input(prompt): the prompt on stdout, then a line from stdin without
 * its newline; EOFError at the end of the input, as in CPython */
char *ty_input(char *prompt)
{
    long cap = 256, n = 0;
    char *s = ty_gcleaf(cap);
    int c;
    fputs(prompt, stdout);
    fflush(stdout);
    while (s && (ty_wait_input(), c = getc(stdin)) != EOF && c != '\n') {
        if (c == 0) continue;
        if (n + 2 > cap) {
            char *t = ty_gcleaf(cap * 2);
            if (t) memcpy(t, s, n);
            s = t;
            cap *= 2;
        }
        if (s) s[n++] = (char)c;
    }
    if (c == EOF && ferror(stdin) && errno == EINTR) {
        clearerr(stdin);
        ty_check_interrupt();
    }
    if (!s) ty_fatal("MemoryError", "out of memory");
    if (c == EOF && !n) ty_fail("EOFError", "EOF when reading a line");
    s[n] = 0;
    return ty_textcheck(s);
}

/* ---- tnn ---- */
static TyModel *model(TyModel *m)
{
    if (!m) ty_fatal("UnboundLocalError", "a Model variable is used before it is assigned");
    return m;
}

static struct tnn_layer *layer(TyModel *m, long i)
{
    if (model(m)->lm) ty_fail("TypeError", "the model is a language model (TLM1), not TNN1 layers");
    if (i < 0 || i >= m->nlayers) ty_fail("IndexError", "layer index out of range");
    return &m->layer[i];
}

TyModel *ty_nload(char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) ty_raise(ty_oserror(errno, path));
    long magic = 0;                    /* the file's first word, in this machine's form (<tnn.h>) */
    if (tlm_rdw(fd, &magic, 1) < 0) magic = 0;
    close(fd);
    TyModel *m = malloc(sizeof(struct tnn_model));   /* never collected (nor scanned) */
    if (!m) ty_fatal("MemoryError", "out of memory");
    if (magic == TLM_MAGIC) {
        if (tlm_load(m, path) < 0) ty_fail("ValueError", msg2("load(): ", path, " is not a usable TLM1 model"));
        return m;
    }
    if (tnn_load(m, path) < 0) ty_fail("ValueError", msg2("load(): ", path, " is not a TNN1 model"));
    return m;
}

TyList *ty_nforward(TyModel *m, TyList *x)
{
    layer(m, 0);
    if (x->len != m->layer[0].cols) ty_fail("ValueError", "forward(): the input length differs from the model's");
    TyList *r = ty_lnew(m->layer[m->nlayers - 1].rows);
    r->len = m->layer[m->nlayers - 1].rows;
    tnn_forward(m, x->v, r->v);
    return r;
}

long ty_nargmax(TyList *xs)
{
    if (!xs->len) ty_fail("ValueError", "argmax() of an empty list");
    return tnn_argmax(xs->v, xs->len);
}

TyList *ty_nplanes(TyList *x, long n)
{
    if (n < 1 || n > 27) ty_fail("ValueError", "planes(): the number of planes must be 1 to 27");
    TyList *r = ty_lnew(n * ((x->len + 26) / 27));
    r->len = n * ((x->len + 26) / 27);
    tnn_planes(x->v, x->len, (int)n, r->v);
    return r;
}

TyList *ty_ndense(TyModel *m, long i, TyList *p)
{
    struct tnn_layer *l = layer(m, i);
    long np = p->len / l->words;
    if (p->len % l->words || np < 1 || np > 27)
        ty_fail("ValueError", "dense(): the planes do not fit the layer (1 to 27 planes of its width)");
    TyList *r = ty_lnew(l->rows);
    r->len = l->rows;
    tnn_dense(l, p->v, (int)np, r->v);
    return r;
}

TyList *ty_nrequant(TyList *v, long levels)
{
    TyList *r = ty_lslice(v, 0, 0, 1, 0);
    tnn_requant(r->v, r->len, levels);
    return r;
}

TyList *ty_nshape(TyModel *m, long i)
{
    struct tnn_layer *l = layer(m, i);
    return ty_lit(2, l->rows, l->cols);
}

char *ty_nname(TyModel *m) { return model(m)->name; }

long ty_nattr(TyModel *m, long which)
{
    model(m);
    if (which == 0) return m->levels;
    if (which == 1) return m->planes;
    return m->lm ? m->lm->nlayers : m->nlayers;
}
