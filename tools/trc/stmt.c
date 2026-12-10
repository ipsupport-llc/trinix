/* stmt.c - statements and function bodies for trc.
 *
 * Statements are parsed and their code is asked of the back end as
 * they go (be_branch, be_expr, be_switch, ...); labels and jumps are
 * out.c's. The frame and the calling convention are the back end's
 * (trivm_frame.c).
 */
#include "trc.h"

char *cur_func;
long frame_size;
static int ret_label, func_no;
static struct type *cur_rettype;

static int brk[64], cont[64];
static int nloop;            /* break/continue targets */

struct swctx {
    long vals[512];
    int labels[512];
    int ncase, deflabel;
};
static struct swctx *sw[16];
static int nsw;

/* A switch's dispatch. In the order of the cases it was a chain of
 * compare-and-branch, one per case: the kernel's system call switch
 * (some 120 cases) spent a third of a getppid() walking it. A switch
 * on a signed value with more than eight cases is now a binary search
 * over the sorted values, about log2(n) compares, each leaf of up to
 * four cases the back end's chain; an unsigned one keeps the chain
 * (the back ends compare signed, and a value's sign extension differs
 * per machine). */
static void sw_tree(long slot, long *vals, int *labels, int lo, int hi, int def)
{
    int n = hi - lo + 1;
    if (n <= 4) { be_switch(slot, vals + lo, labels + lo, n, def); return; }
    int mid = lo + n / 2, left = new_label();
    be_switch_lt(slot, vals[mid], left);
    sw_tree(slot, vals, labels, mid, hi, def);
    label(left);
    sw_tree(slot, vals, labels, lo, mid - 1, def);
}

static void sw_dispatch(long slot, struct swctx *c, int def, int is_signed)
{
    int n = c->ncase;
    if (!is_signed || n <= 8) { be_switch(slot, c->vals, c->labels, n, def); return; }
    long *v = xalloc(n * sizeof(long));
    int *l = xalloc(n * sizeof(int));
    for (int i = 0; i < n; i++) {           /* insertion sort by value */
        int j = i;
        while (j > 0 && v[j - 1] > c->vals[i]) { v[j] = v[j - 1]; l[j] = l[j - 1]; j--; }
        v[j] = c->vals[i];
        l[j] = c->labels[i];
    }
    sw_tree(slot, v, l, 0, n - 1, def);
    free(v);
    free(l);
}

static int iskw(char *s) { return tok->kind == T_ID && !strcmp(tok->s, s); }

/* Labels code outside a statement can jump to (case, default, goto):
 * a dropped branch must define none. */
static long nentries;
static int dead;                     /* inside a branch being dropped */

/* the branch of an if whose test is a constant false: parsed, then its
 * code dropped (`if (sizeof(long) == 8) ...`, libtommath's MP_HAS), so
 * the functions only it calls need not exist */
static void dead_stmt(void)
{
    int skip = new_label(), outer = dead;
    long mark = out_mark(), entries = nentries;
    if (!outer) for (struct sym *s = globals_list; s; s = s->gnext) s->used_before = s->used;
    emit_jump(skip);                  /* kept when something jumps in */
    dead = 1;
    stmt();
    dead = outer;
    if (!outer && nentries == entries) {
        out_cut(mark);
        for (struct sym *s = globals_list; s; s = s->gnext) s->used = s->used_before;
    }
    label(skip);
}


static void block(void)
{
    int regs = regs_mark();
    scope_push();
    while (!is("}") && tok->kind != T_EOF) {
        if (is_typename() && !(peek()->kind == T_PUNCT && !strcmp(peek()->s, ":")))
            local_decl();
        else stmt();
    }
    expect("}");
    scope_pop();
    regs_release(regs);
}

static void goto_label(char *name, char *buf, int n)
{
    snprintf(buf, n, ".G%d_%s", func_no, name);
}

void stmt(void)
{
    int l1, l2, l3;
    char buf[128];
    if (accept("{")) { block(); return; }
    if (accept(";")) return;
    if (iskw("if")) {
        next();
        expect("(");
        long mark = out_mark();
        struct node *c = expr();
        expect(")");
        if (!out_since(mark) && c->kind == N_NUM && !c->big && is_int(c->ty)) {
            if (c->val) stmt(); else dead_stmt();
            if (iskw("else")) {
                next();
                if (c->val) dead_stmt(); else stmt();
            }
            return;
        }
        l1 = new_label();
        be_branch(c, l1, 0);
        stmt();
        if (iskw("else")) {
            next();
            l2 = new_label();
            emit_jump(l2);
            label(l1);
            stmt();
            label(l2);
        } else label(l1);
        return;
    }
    if (iskw("while")) {                 /* the test goes at the bottom */
        next();
        l1 = new_label();                /* body */
        l2 = new_label();                /* break */
        l3 = new_label();                /* test, continue */
        expect("(");
        long mark = out_mark();
        struct node *c = expr();
        expect(")");
        if (out_since(mark)) {           /* parsing emitted code: keep it in order */
            label(l3);
            be_branch(c, l2, 0);
            c = 0;
        } else if (!(c->kind == N_NUM && c->val)) emit_jump(l3);
        label(l1);
        brk[nloop] = l2; cont[nloop] = l3; nloop++;
        stmt();
        nloop--;
        if (c) { label(l3); be_branch(c, l1, 1); }
        else emit_jump(l3);
        label(l2);
        return;
    }
    if (iskw("do")) {
        next();
        l1 = new_label();
        l2 = new_label();
        l3 = new_label();
        label(l1);
        brk[nloop] = l2; cont[nloop] = l3; nloop++;
        stmt();
        nloop--;
        label(l3);
        if (!iskw("while")) error("expected while after do body", 0);
        next();
        expect("(");
        struct node *c = expr();
        expect(")");
        expect(";");
        be_branch(c, l1, 1);
        label(l2);
        return;
    }
    if (iskw("for")) {
        next();
        expect("(");
        int regs = regs_mark();
        scope_push();
        if (!accept(";")) {
            if (is_typename()) local_decl();
            else { be_void(expr()); expect(";"); }
        }
        l1 = new_label();                /* body */
        l2 = new_label();                /* break */
        l3 = new_label();                /* continue: the increment */
        int l4 = new_label();            /* the test */
        long mark = out_mark();
        struct node *c = 0, *inc = 0;
        if (!is(";")) c = expr();
        expect(";");
        if (!is(")")) inc = expr();
        expect(")");
        int rotated = !out_since(mark);
        if (!rotated) {                  /* parsing emitted code: test at the top */
            label(l4);
            if (c) be_branch(c, l2, 0);
        } else if (c && !(c->kind == N_NUM && c->val)) emit_jump(l4);
        label(l1);
        brk[nloop] = l2; cont[nloop] = l3; nloop++;
        stmt();
        nloop--;
        label(l3);
        if (inc) be_void(inc);
        if (!rotated) emit_jump(l4);
        else if (c) { label(l4); be_branch(c, l1, 1); }
        else emit_jump(l1);
        label(l2);
        scope_pop();
        regs_release(regs);
        return;
    }
    if (iskw("switch")) {
        next();
        expect("(");
        struct node *v = expr();
        if (is_wide(v->ty)) v = mk_cast(v, ty_int);
        expect(")");
        long slot = be_switch_value(v);
        l1 = new_label();          /* dispatch */
        l2 = new_label();          /* break */
        emit_jump(l1);
        struct swctx *c = xalloc(sizeof(struct swctx));
        if (nsw >= 16) fatal("switch nested too deep", 0);
        sw[nsw++] = c;
        brk[nloop] = l2; cont[nloop] = nloop ? cont[nloop - 1] : 0; nloop++;
        stmt();
        nloop--;
        nsw--;
        emit_jump(l2);
        label(l1);
        sw_dispatch(slot, c, c->deflabel ? c->deflabel : l2, !is_unsigned(v->ty));
        label(l2);
        free(c);
        return;
    }
    if (iskw("case")) {
        next();
        long v = const_expr();
        expect(":");
        if (!nsw) { error("case outside switch", 0); return; }
        struct swctx *c = sw[nsw - 1];
        if (c->ncase >= 512) fatal("too many cases", 0);
        for (int i = 0; i < c->ncase; i++) if (c->vals[i] == v) error("duplicate case", 0);
        c->vals[c->ncase] = v;
        c->labels[c->ncase] = new_label();
        nentries++;
        label(c->labels[c->ncase]);
        c->ncase++;
        stmt();
        return;
    }
    if (iskw("default")) {
        next();
        expect(":");
        if (!nsw) { error("default outside switch", 0); return; }
        sw[nsw - 1]->deflabel = new_label();
        nentries++;
        label(sw[nsw - 1]->deflabel);
        stmt();
        return;
    }
    if (iskw("break")) {
        next();
        expect(";");
        if (!nloop) error("break outside loop or switch", 0);
        else emit_jump(brk[nloop - 1]);
        return;
    }
    if (iskw("continue")) {
        next();
        expect(";");
        if (!nloop || !cont[nloop - 1]) error("continue outside loop", 0);
        else emit_jump(cont[nloop - 1]);
        return;
    }
    if (iskw("return")) {
        next();
        if (!is(";")) be_return(expr(), cur_rettype);
        expect(";");
        emit_jump(ret_label);
        return;
    }
    if (iskw("goto")) {
        next();
        if (tok->kind != T_ID) error("expected label", 0);
        else { goto_label(tok->s, buf, sizeof buf); be_goto(buf); next(); }
        expect(";");
        return;
    }
    if (tok->kind == T_ID && peek()->kind == T_PUNCT && !strcmp(peek()->s, ":")) {
        goto_label(tok->s, buf, sizeof buf);
        nentries++;
        named_label(buf);
        next();
        next();
        if (is("}")) return;
        stmt();
        return;
    }
    be_void(expr());
    expect(";");
}

void function_body(struct sym *fn, struct param *params)
{
    int i = 0;
    out_flush();                          /* the body is buffered from here */
    cur_func = fn->name;
    cur_rettype = fn->ty->base;
    frame_size = 0;
    func_no++;
    ret_label = new_label();
    nloop = 0;
    nsw = 0;
    regs_prescan();                       /* tok is the body's "{" */
    int preg_ok = 1;                      /* no parameter may live in a register */
    for (struct param *p = params; p; p = p->next) {
        if (p->name && regs_taken(p->name)) preg_ok = 0;   /* e.g. va_start */
        if (p->name) regs_param(p->name);
    }
    struct sym *pregs[64];
    int npregs = 0;
    scope_push();
    be_func_begin(fn);
    for (struct param *p = params; p; p = p->next, i++) {
        long here = be_param_home(p->ty);
        if (!p->name) continue;
        struct sym *s = add_sym(p->name, S_LOCAL, p->ty);
        s->off = here;
        if (preg_ok && npregs < 64) {
            regs_assign(s);
            if (s->reg) pregs[npregs++] = s;
        }
    }
    expect("{");
    block();
    scope_pop();
    be_func_end(fn, ret_label, pregs, npregs);
    nfree_all();
}
