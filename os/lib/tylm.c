/* tylm.c - the language-model functions of Tryton's tnn module
 * (docs/TRYTON-TNN.md): bindings to the TLM1 part of libtnn (os/lib/tlm.c).
 * tests/ty/tnn.py checks and fails the same way on the host. */
#include <stdlib.h>
#include <string.h>
#include <tnn.h>
#include <tryton.h>

static struct tlm *lm(TyModel *m, char *what)
{
    if (!m) ty_fail("UnboundLocalError", "a Model variable is used before it is assigned");
    if (!m->lm) {
        char *s = ty_gcleaf(strlen(what) + 40);
        strcpy(s, what);
        strcat(s, "(): the model is not a language model");
        ty_fail("TypeError", s);
    }
    return m->lm;
}

static void range(long v, long n, char *what)
{
    if (v < 0 || v >= n) ty_fail("IndexError", what);
}

TyList *ty_lencode(TyModel *m, char *s)
{
    struct tlm *t = lm(m, "encode");
    long max = strlen(s) * 3 + 1;
    TyList *r = ty_lnew(max);
    r->len = tlm_encode(t, s, r->v, max);
    return r;
}

char *ty_lpiece(TyModel *m, long tok)
{
    struct tlm *t = lm(m, "piece");
    range(tok, t->vocab, "token out of range");
    /* on a byte machine a piece is UTF-8: a character completed from
     * an earlier token can take 3 bytes for one token byte */
    char *s = ty_gcleaf(tok < t->ntok ? 3 * (t->toff[tok + 1] - t->toff[tok]) + 4 : 4);
    tlm_piece(t, tok, s);
    return s;
}

long ty_lembed(TyModel *m, long tok)
{
    struct tlm *t = lm(m, "embed");
    range(tok, t->vocab, "token out of range");
    if (tlm_embed(t, tok) < 0) ty_fail("OSError", "embed(): cannot read the model file");
    return 0;
}

long ty_lattn(TyModel *m, long l, long pos)
{
    struct tlm *t = lm(m, "attn");
    range(l, t->nlayers, "layer index out of range");
    range(pos, t->ctx, "position out of range (0 to the model's ctx - 1)");
    tlm_attn(t, l, pos);
    return 0;
}

long ty_lmlp(TyModel *m, long l)
{
    struct tlm *t = lm(m, "mlp");
    range(l, t->nlayers, "layer index out of range");
    tlm_mlp(t, l);
    return 0;
}

long ty_lhead(TyModel *m) { return tlm_head(lm(m, "head")); }

long ty_llogit(TyModel *m, long i)
{
    struct tlm *t = lm(m, "logit");
    range(i, t->vocab, "logit index out of range");
    return t->logits[i];
}

/* set_logit(m, i, v): change logit i before sample() (penalties) */
long ty_lsetlogit(TyModel *m, long i, long v)
{
    struct tlm *t = lm(m, "set_logit");
    range(i, t->vocab, "logit index out of range");
    t->logits[i] = v;
    return 0;
}

long ty_lsample(TyModel *m, long temp, long r)
{
    struct tlm *t = lm(m, "sample");
    if (r < 0) ty_fail("ValueError", "sample(): the random number must be >= 0");
    return tlm_sample(t, temp, r);
}

/* cdf(m, tok): [cum, freq, total] of tok under the last head() */
TyList *ty_lcdf(TyModel *m, long tok)
{
    struct tlm *t = lm(m, "cdf");
    long v[3];
    range(tok, t->vocab, "token out of range");
    tlm_cdf(t, tok, v);
    return ty_lit(3, v[0], v[1], v[2]);
}

/* findcdf(m, cum): [tok, cum, freq, total] holding cum */
TyList *ty_lfindcdf(TyModel *m, long cum)
{
    struct tlm *t = lm(m, "findcdf");
    long v[4];
    range(cum, tlm_totalfreq(t), "cumulative frequency out of range");
    tlm_findcdf(t, cum, v);
    return ty_lit(4, v[0], v[1], v[2], v[3]);
}

long ty_ltotalfreq(TyModel *m) { return tlm_totalfreq(lm(m, "totalfreq")); }

long ty_lmodelid(TyModel *m) { return tlm_modelid(lm(m, "modelid")); }

/* slots(m, n, ctx): the KV cache as n sequences of ctx positions each */
long ty_lslots(TyModel *m, long n, long ctx)
{
    struct tlm *t = lm(m, "slots");
    if (n < 1) ty_fail("ValueError", "slots(): the number of slots must be at least 1");
    if (ctx < 1 || ctx > t->ctx0) ty_fail("ValueError", "slots(): ctx must be 1 to the model's context");
    if (tlm_slots(t, n, ctx) < 0) ty_fail("MemoryError", "slots(): no memory for the KV cache");
    return 0;
}

/* use_slot(m, i): attn() and piece() work on slot i */
long ty_luseslot(TyModel *m, long i)
{
    struct tlm *t = lm(m, "use_slot");
    range(i, t->nslots, "slot index out of range");
    tlm_use_slot(t, i);
    return 0;
}

/* m.ctx, m.dim, m.vocab, m.eos */
long ty_lattr(TyModel *m, long which)
{
    static char *names[] = { "ctx", "dim", "vocab", "eos" };
    if (!m) ty_fail("UnboundLocalError", "a Model variable is used before it is assigned");
    if (!m->lm) {
        char *s = ty_gcleaf(64);
        strcpy(s, "'Model' object has no attribute '");
        strcat(s, names[which]);
        strcat(s, "'");
        ty_fail("AttributeError", s);
    }
    return which == 0 ? m->lm->ctx : which == 1 ? m->lm->dim : which == 2 ? m->lm->vocab : m->lm->eos;
}
