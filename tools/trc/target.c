/* target.c - the targets trc knows: their facts, their data model and
 * the dispatch of the be_* hooks (trc.h) and the peephole table (peep.h)
 * to their back ends. A switch on T->id, Plan 9 style: one binary, every
 * target, and a crash report names the hook (TOOLCHAIN-TARGETS.md §2.4).
 *
 * Adding a target: an entry in targets[], its types in target_init and
 * its layout rules, and a case in every hook below.
 */
#include "trc.h"
#include "trivm/trivm.h"
#include "rv64/rv64.h"
#include "x86_64/x86_64.h"
#include "peep.h"
#include "tfconv.h"
#include "bfconv.h"

static char *trivm_predef[] = { "__trivm__", "1", 0 };

/* riscv64: TOOLCHAIN-RV64.md §3.3. RV64G with the lp64 ABI: the F and
 * D instructions are there (__riscv_flen), floats travel in integer
 * registers (__riscv_float_abi_soft) */
static char *rv64_predef[] = {
    "__riscv", "1", "__riscv_xlen", "64", "__riscv_float_abi_soft", "1", "__riscv_mul", "1",
    "__riscv_flen", "64", "__riscv_fdiv", "1", "__riscv_fsqrt", "1",
    "__riscv_atomic", "1", "__LP64__", "1", "_LP64", "1", "__CHAR_UNSIGNED__", "1",
    "__SIZEOF_INT__", "4", "__SIZEOF_LONG__", "8", "__SIZEOF_POINTER__", "8",
    "__ORDER_LITTLE_ENDIAN__", "1234", "__ORDER_BIG_ENDIAN__", "4321",
    "__BYTE_ORDER__", "__ORDER_LITTLE_ENDIAN__", 0
};

/* x86_64: docs/PORT-X86-64.md §2. LP64 with a signed char; SSE2 is
 * part of the machine, floats travel in integer registers in stage 1 */
static char *x86_64_predef[] = {
    "__x86_64__", "1", "__x86_64", "1", "__LP64__", "1", "_LP64", "1",
    "__SIZEOF_INT__", "4", "__SIZEOF_LONG__", "8", "__SIZEOF_POINTER__", "8",
    "__ORDER_LITTLE_ENDIAN__", "1234", "__ORDER_BIG_ENDIAN__", "4321",
    "__BYTE_ORDER__", "__ORDER_LITTLE_ENDIAN__", 0
};

static struct target targets[] = {
    { "trivm", TGT_TRIVM, 1, 3, 3, trivm_predef },
#ifndef __trivm__                       /* a trc running on trivm has no binary back end (nobin/stubs.c) */
    { "riscv64", TGT_RV64, 0, 8, 8, rv64_predef },
    { "x86_64", TGT_X86_64, 0, 8, 8, x86_64_predef },
#endif
    { 0, 0, 0, 0, 0, 0 }
};

/* without --target, the machine trc runs on when it runs in trinix (the
 * native compiler), else trivm */
#if defined(__trinix__) && defined(__riscv)
struct target *T = &targets[1];
#elif defined(__trinix__) && defined(__x86_64__)
struct target *T = &targets[2];
#else
struct target *T = &targets[0];
#endif

struct target *target_find(char *name)
{
    for (int i = 0; targets[i].name; i++)
        if (!strcmp(targets[i].name, name)) return &targets[i];
    return 0;
}

char *target_names(void)
{
    static char buf[128];
    int n = 0;
    for (int i = 0; targets[i].name; i++)
        n += snprintf(buf + n, sizeof buf - n, "%s%s", i ? " " : "", targets[i].name);
    return buf;
}

static void none(void) { fatal("internal: no back end for the target", T->name); }

/* ---- the data model ---- */

static struct type *int_type(int kind, long size, int ct, int rank, int uns, int prec)
{
    struct type *t = new_type(kind, size);
    t->ct = ct;
    t->rank = rank;
    t->uns = uns;
    t->prec = prec;
    return t;
}

/* trivm: int is a word (27 trits, 41 value bits); unsigned types wrap
 * by a modulus; short and long are int, unsigned long is unsigned int,
 * _Bool is int (aliases: the same objects) */
static void trivm_types(void)
{
    ty_void = new_type(TY_VOID, 1);
    ty_char = int_type(TY_CHAR, 1, CT_CHAR, 2, 0, 13);   /* a tryte: -9841..9841 */
    ty_int = int_type(TY_INT, 3, CT_INT, 4, 0, 41);
    ty_uchar = int_type(TY_CHAR, 1, CT_UCHAR, 2, 1, 15);
    ty_uchar->umod = 19683;                  /* a whole tryte: 0..19682 */
    ty_byte = int_type(TY_CHAR, 1, CT_UCHAR, 2, 1, 8);
    ty_byte->umod = 256;                     /* uint8_t, unsigned char under byte_char */
    ty_ushort = int_type(TY_INT, 3, CT_USHORT, 3, 1, 16);
    ty_ushort->umod = 65536;
    ty_uint = int_type(TY_INT, 3, CT_UINT, 4, 1, 32);
    ty_uint->umod = UMOD32;
    ty_llong = int_type(TY_INT, 6, CT_LLONG, 6, 0, 63);   /* two words: lo, hi (32 bits each) */
    ty_llong->wide = 1;
    ty_ullong = int_type(TY_INT, 6, CT_ULLONG, 6, 1, 64);
    ty_ullong->wide = 2;
    ty_float = new_type(TY_FLOAT, 3);         /* 21-trit mantissa (docs/ISA.md) */
    ty_double = new_type(TY_FLOAT, 6);        /* 45-trit mantissa, two words */
    ty_double->wide = 3;
}

void target_init(void)
{
    switch (T->id) {
    case TGT_TRIVM: trivm_types(); break;
    case TGT_RV64: rv_types(); break;
    case TGT_X86_64: x_types(); break;
    default: none();
    }
    for (int i = 0; T->predef[i]; i += 2) define_macro_str(T->predef[i], T->predef[i + 1]);
}

static struct type *trivm_ctype(int ct)
{
    switch (ct) {
    case CT_CHAR: case CT_SCHAR: return ty_char;
    case CT_UCHAR: return byte_char ? ty_byte : ty_uchar;   /* #pragma trc byte_char */
    case CT_USHORT: return ty_ushort;
    case CT_UINT: case CT_ULONG: return ty_uint;
    case CT_LLONG: return ty_llong;
    case CT_ULLONG: return ty_ullong;
    }
    return ty_int;                           /* _Bool, short, int, long */
}

struct type *tgt_ctype(int ct)
{
    switch (T->id) {
    case TGT_TRIVM: return trivm_ctype(ct);
    case TGT_RV64: return rv_ctype(ct);
    case TGT_X86_64: return x_ctype(ct);
    }
    none();
    return ty_int;
}

/* ---- constants ---- */

static long ipow2(long n)
{
    long v = 1;
    while (n-- > 0) v = v * 2;
    return v;
}

/* trivm folds in a word, as the machine computes: a host long here,
 * within the word on any host */
static long trivm_fold(int op, long x, long y, int *ok)
{
    *ok = 1;
    switch (op) {
    case OP_ADD: return x + y;
    case OP_SUB: return x - y;
    case OP_MUL: return x * y;
    case OP_DIV: if (y) return x / y; break;
    case OP_MOD: if (y) return x % y; break;
    case OP_SHL: if (y >= 0 && y < 42) return x * ipow2(y); break;
    case OP_SHR:
        if (y >= 0 && y < 42) {
            long d = ipow2(y), q = x / d;
            if (x < 0 && q * d != x) q--;
            return q;
        }
        break;
    case OP_AND: return x & y;
    case OP_OR: return x | y;
    case OP_XOR: return x ^ y;
    case OP_EQ: return x == y;
    case OP_NE: return x != y;
    case OP_LT: return x < y;
    case OP_LE: return x <= y;
    case OP_GT: return x > y;
    case OP_GE: return x >= y;
    }
    *ok = 0;
    return 0;
}

/* r = a op b in type t; 0 when it cannot be folded (a division by zero) */
int tgt_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r)
{
    int ok = 0;
    (void)t;
    switch (T->id) {
    case TGT_TRIVM: cv_set(r, trivm_fold(op, cv_long(a), cv_long(b), &ok)); return ok;
    case TGT_RV64: return rv_fold(op, a, b, t, r);
    case TGT_X86_64: return x_fold(op, a, b, t, r);
    }
    none();
    return 0;
}

/* trivm: char wraps to a balanced tryte, an unsigned type by its modulus */
static long trivm_wrap(long v, struct type *t)
{
    if (t->kind == TY_CHAR && !t->umod) {
        v = v % 19683;
        if (v > 9841) v -= 19683;
        if (v < -9841) v += 19683;
        return v;
    }
    if (!t->umod) return v;
    v = v % t->umod;
    if (v < 0) v += t->umod;
    return v;
}

/* the constant v of type from (0: any) converted to type to. On trivm a
 * two-word value beyond a word (its limbs read unsigned) keeps its low
 * 41 bits first */
void tgt_convert(struct cval *v, struct type *from, struct type *to)
{
    long x;
    switch (T->id) {
    case TGT_TRIVM:
        if (from && from->wide && (v->hi > 887 || (v->hi == 887 && v->lo > 3162750941L)))
            x = v->hi % 512 * CV_LIMB + v->lo;
        else x = cv_long(v);
        cv_set(v, trivm_wrap(x, to));
        return;
    case TGT_RV64: rv_convert_cv(v, to); return;
    case TGT_X86_64: x_convert_cv(v, to); return;
    }
    none();
}

/* an integer literal's type, from its value and suffixes (n->big: beyond
 * a 27-trit word; longs: 1 for L, 2 for LL; dec: written in decimal).
 * trivm: int, unsigned int, or long long when big or LL */
struct type *tgt_lit_type(struct node *n, int uns, int longs, int dec)
{
    switch (T->id) {
    case TGT_RV64: return rv_lit_type(n, uns, longs, dec);
    case TGT_X86_64: return x_lit_type(n, uns, longs, dec);
    case TGT_TRIVM:
        if (n->big || longs >= 2) return uns ? ty_ullong : ty_llong;
        if (uns) return n->val >= UMOD32 ? ty_ullong : ty_uint;
        return ty_int;
    }
    none();
    return ty_int;
}

/* a string literal's code points as the target's char units, in place
 * (cap: room in s); trivm: one code point per tryte, and a code point a
 * tryte cannot hold (above 19682, e.g. U+FDFC) becomes '?', like a
 * character outside an execution character set, instead of wrapping
 * into some other character */
int tgt_str_units(long *s, int n, int cap)
{
    int i;
    (void)cap;
    switch (T->id) {
    case TGT_TRIVM:
        for (i = 0; i < n; i++)
            if (s[i] > 19682 || s[i] < -9841) s[i] = '?';
        return n;
    case TGT_RV64: return rv_str_units(s, n, cap);
    case TGT_X86_64: return x_str_units(s, n, cap);
    }
    none();
    return n;
}

/* floating constants: trivm's ternary format (tfconv.c), IEEE binary32
 * and binary64 on riscv64 (bfconv.c), exactly */
void tgt_fconst(char *digits, int nd, long dexp, int sign, struct type *t, long *lo, long *hi)
{
    *lo = *hi = 0;
    switch (T->id) {
    case TGT_TRIVM: __tf_from_dec(digits, nd, dexp, sign, is_dbl(t), lo, hi); return;
    case TGT_RV64: case TGT_X86_64: __bf_from_dec(digits, nd, dexp, sign, is_dbl(t), lo, hi); return;
    }
    none();
}

int tgt_farith(int op, struct node *a, struct node *b, struct type *t, long *lo, long *hi)
{
    int c = op == OP_ADD ? '+' : op == OP_SUB ? '-' : op == OP_MUL ? '*' : '/';
    switch (T->id) {
    case TGT_TRIVM: return __tf_arith(c, a->w_lo, a->w_hi, b->w_lo, b->w_hi, is_dbl(t), lo, hi);
    case TGT_RV64: case TGT_X86_64: return __bf_arith(c, a->w_lo, a->w_hi, b->w_lo, b->w_hi, is_dbl(t), lo, hi);
    }
    none();
    return 0;
}

void tgt_fconv(struct node *n, struct type *t, long *lo, long *hi)
{
    *lo = *hi = 0;
    switch (T->id) {
    case TGT_TRIVM: __tf_convert(n->w_lo, n->w_hi, is_dbl(n->ty), is_dbl(t), lo, hi); return;
    case TGT_RV64: case TGT_X86_64: __bf_convert(n->w_lo, n->w_hi, is_dbl(n->ty), is_dbl(t), lo, hi); return;
    }
    none();
}

long tgt_fto_long(struct node *n)
{
    switch (T->id) { case TGT_TRIVM: return __tf_to_long(n->w_lo, n->w_hi, is_dbl(n->ty)); }
    none();
    return 0;
}

/* binary targets: a comparison of floating constants, 0 or 1; -1 when
 * it is not folded (trivm) */
int tgt_fcmp(int op, struct node *a, struct node *b)
{
    int c;
    switch (T->id) {
    case TGT_TRIVM: return -1;
    case TGT_RV64: case TGT_X86_64:
        c = __bf_cmp(a->w_lo, a->w_hi, b->w_lo, b->w_hi, is_dbl(a->ty));
        if (c == 2) return op == OP_NE;            /* unordered: only != holds */
        return op == OP_EQ ? c == 0 : op == OP_NE ? c != 0 : op == OP_LT ? c < 0 :
               op == OP_LE ? c <= 0 : op == OP_GT ? c > 0 : c >= 0;
    }
    none();
    return -1;
}

/* binary targets: a floating constant converted to integer type t, as
 * the machine converts it (toward zero; riscv64 saturates, NaN gives
 * the largest value); a char or short goes through int */
void tgt_fto_int(struct node *n, struct type *t, struct cval *v)
{
    int bits = t->size >= 8 || t->kind == TY_PTR ? 64 : 32;
    switch (T->id) {
    case TGT_RV64: case TGT_X86_64:
        __bf_to_int(n->w_lo, n->w_hi, is_dbl(n->ty), t->uns && t->size >= 4, bits, &v->lo, &v->hi);
        return;
    }
    none();
}

/* an integer constant converted to floating type t, exactly rounded */
int tgt_ffrom_int(struct cval *v, int uns, struct type *t, long *lo, long *hi)
{
    switch (T->id) {
    case TGT_TRIVM: return 0;
    case TGT_RV64: case TGT_X86_64: __bf_from_int(v->lo, v->hi, uns, is_dbl(t), lo, hi); return 1;
    }
    none();
    return 0;
}

void tgt_fneg(struct node *n, long *lo, long *hi)
{
    *lo = *hi = 0;
    switch (T->id) { case TGT_TRIVM: __tf_neg(n->w_lo, n->w_hi, is_dbl(n->ty), lo, hi); return; case TGT_RV64: case TGT_X86_64: __bf_neg(n->w_lo, n->w_hi, is_dbl(n->ty), lo, hi); return; }
    none();
}

int tgt_fiszero(struct node *n)
{
    switch (T->id) { case TGT_TRIVM: return __tf_iszero(n->w_lo, n->w_hi, is_dbl(n->ty)); case TGT_RV64: case TGT_X86_64: return __bf_iszero(n->w_lo, n->w_hi, is_dbl(n->ty)); }
    none();
    return 0;
}

/* trivm: an array of anything but chars is padded to whole words */
long tgt_array_size(struct type *elem, long len)
{
    long size = len < 0 ? 0 : elem->size * len;
    switch (T->id) {
    case TGT_TRIVM: return elem->kind != TY_CHAR ? (size + 2) / 3 * 3 : size;
    case TGT_RV64: case TGT_X86_64: return size;
    }
    none();
    return size;
}

/* trivm: words are 3-aligned and a struct holding one is padded to whole
 * words; a struct of chars only (a 512-byte tar header) keeps its exact
 * size; a union is its largest member, padded to a word */
static void trivm_layout(struct type *t)
{
    long off = 0;
    if (t->is_union) {                       /* every member at offset 0 */
        long max = 0;
        for (struct member *m = t->members; m; m = m->next) {
            m->off = 0;
            if (m->ty->size > max) max = m->ty->size;
        }
        t->size = (max + 2) / 3 * 3;
        if (t->size == 0) t->size = 3;
        t->complete = 1;
        return;
    }
    int words = 0;
    for (struct member *m = t->members; m; m = m->next) {
        if (m->ty->kind != TY_CHAR && !(m->ty->kind == TY_ARRAY && m->ty->base->kind == TY_CHAR)) {
            off = (off + 2) / 3 * 3;
            words = 1;
        }
        m->off = off;
        off += m->ty->size;
    }
    t->size = words ? (off + 2) / 3 * 3 : off;
    if (t->size == 0) t->size = 3;
    t->complete = 1;
}

void tgt_layout(struct type *t)
{
    switch (T->id) {
    case TGT_TRIVM: trivm_layout(t); return;
    case TGT_RV64: rv_layout(t); return;
    case TGT_X86_64: x_layout(t); return;
    }
    none();
}

long tgt_align(struct type *t)
{
    switch (T->id) { case TGT_RV64: return rv_align(t); case TGT_X86_64: return x_align(t); }
    return 1;
}

/* ---- the back end's hooks ---- */

void be_file_begin(char *src) { switch (T->id) { case TGT_TRIVM: tv_file_begin(src); return; case TGT_RV64: rv_file_begin(src); return; case TGT_X86_64: x_file_begin(src); return; } none(); }
void be_file_end(void) { switch (T->id) { case TGT_TRIVM: tv_file_end(); return; case TGT_RV64: rv_file_end(); return; case TGT_X86_64: x_file_end(); return; } none(); }
void be_func_begin(struct sym *fn) { switch (T->id) { case TGT_TRIVM: tv_func_begin(fn); return; case TGT_RV64: rv_func_begin(fn); return; case TGT_X86_64: x_func_begin(fn); return; } none(); }

long be_param_home(struct type *t)
{
    switch (T->id) { case TGT_TRIVM: return tv_param_home(t); case TGT_RV64: return rv_param_home(t); case TGT_X86_64: return x_param_home(t); }
    none();
    return 0;
}

void be_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs)
{
    switch (T->id) { case TGT_TRIVM: tv_func_end(fn, ret_label, pregs, npregs); return; case TGT_RV64: rv_func_end(fn, ret_label, pregs, npregs); return; case TGT_X86_64: x_func_end(fn, ret_label, pregs, npregs); return; }
    none();
}

void be_expr(struct node *n) { switch (T->id) { case TGT_TRIVM: tv_expr(n); return; case TGT_RV64: rv_expr(n); return; case TGT_X86_64: x_expr(n); return; } none(); }
void be_void(struct node *n) { switch (T->id) { case TGT_TRIVM: tv_void(n); return; case TGT_RV64: rv_void(n); return; case TGT_X86_64: x_void(n); return; } none(); }

void be_branch(struct node *n, int label, int jump_if)
{
    switch (T->id) { case TGT_TRIVM: tv_branch(n, label, jump_if); return; case TGT_RV64: rv_cond(n, label, jump_if); return; case TGT_X86_64: x_cond(n, label, jump_if); return; }
    none();
}

void be_return(struct node *e, struct type *rettype)
{
    switch (T->id) { case TGT_TRIVM: tv_return(e, rettype); return; case TGT_RV64: rv_return(e, rettype); return; case TGT_X86_64: x_return(e, rettype); return; }
    none();
}

long be_switch_value(struct node *v)
{
    switch (T->id) { case TGT_TRIVM: return tv_switch_value(v); case TGT_RV64: return rv_switch_value(v); case TGT_X86_64: return x_switch_value(v); }
    none();
    return 0;
}

void be_switch(long slot, long *vals, int *labels, int n, int deflabel)
{
    switch (T->id) { case TGT_TRIVM: tv_switch(slot, vals, labels, n, deflabel); return; case TGT_RV64: rv_switch(slot, vals, labels, n, deflabel); return; case TGT_X86_64: x_switch(slot, vals, labels, n, deflabel); return; }
    none();
}

void be_switch_lt(long slot, long val, int label)
{
    switch (T->id) { case TGT_TRIVM: tv_switch_lt(slot, val, label); return; case TGT_RV64: rv_switch_lt(slot, val, label); return; case TGT_X86_64: x_switch_lt(slot, val, label); return; }
    none();
}

void be_goto(char *name) { switch (T->id) { case TGT_TRIVM: tv_goto(name); return; case TGT_RV64: rv_goto(name); return; case TGT_X86_64: x_goto(name); return; } none(); }

int be_jump_line(char *buf, int size, int l)
{
    switch (T->id) { case TGT_TRIVM: return tv_jump_line(buf, size, l); case TGT_RV64: return rv_jump_line(buf, size, l); case TGT_X86_64: return x_jump_line(buf, size, l); }
    none();
    return 0;
}

long be_frame_slot(long size)
{
    switch (T->id) { case TGT_TRIVM: return tv_frame_slot(size); case TGT_RV64: return rv_frame_slot(size); case TGT_X86_64: return x_frame_slot(size); }
    none();
    return 0;
}

int be_nregs(void) { switch (T->id) { case TGT_TRIVM: return tv_nregs(); case TGT_RV64: return rv_nregs(); case TGT_X86_64: return x_nregs(); } none(); return 0; }
int be_regnum(int i) { switch (T->id) { case TGT_TRIVM: return tv_regnum(i); case TGT_RV64: return rv_regnum(i); case TGT_X86_64: return x_regnum(i); } none(); return 0; }
int be_reg_ok(struct type *t) { switch (T->id) { case TGT_TRIVM: return tv_reg_ok(t); case TGT_RV64: return rv_reg_ok(t); case TGT_X86_64: return x_reg_ok(t); } none(); return 0; }

void be_data(char *label, struct type *t, struct ditem *d, int n, int isstatic)
{
    switch (T->id) { case TGT_TRIVM: tv_data(label, t, d, n, isstatic); return; case TGT_RV64: rv_data(label, t, d, n, isstatic); return; case TGT_X86_64: x_data(label, t, d, n, isstatic); return; }
    none();
}

void be_bss(char *label, long size, int isstatic)
{
    switch (T->id) { case TGT_TRIVM: tv_bss(label, size, isstatic); return; case TGT_RV64: rv_bss(label, size, isstatic); return; case TGT_X86_64: x_bss(label, size, isstatic); return; }
    none();
}

void be_local_init(long off, struct type *t, struct item *items, int n, int reg)
{
    switch (T->id) { case TGT_TRIVM: tv_local_init(off, t, items, n, reg); return; case TGT_RV64: rv_local_init(off, t, items, n, reg); return; case TGT_X86_64: x_local_init(off, t, items, n, reg); return; }
    none();
}

void be_strings(void) { switch (T->id) { case TGT_TRIVM: tv_strings(); return; case TGT_RV64: rv_strings(); return; case TGT_X86_64: x_strings(); return; } none(); }

/* ---- the peephole engine's table ---- */

int pk_kind(struct pline *p) { switch (T->id) { case TGT_TRIVM: return tv_pk_kind(p); case TGT_RV64: return rv_pk_kind(p); case TGT_X86_64: return x_pk_kind(p); } none(); return 0; }
int pk_acc_use(struct pline *p) { switch (T->id) { case TGT_TRIVM: return tv_pk_acc_use(p); case TGT_RV64: return rv_pk_acc_use(p); case TGT_X86_64: return x_pk_acc_use(p); } none(); return 1; }
int pk_writes_first(struct pline *p) { switch (T->id) { case TGT_TRIVM: return tv_pk_writes_first(p); case TGT_RV64: return rv_pk_writes_first(p); case TGT_X86_64: return x_pk_writes_first(p); } none(); return 0; }
int pk_is_move(struct pline *p) { switch (T->id) { case TGT_TRIVM: return tv_pk_is_move(p); case TGT_RV64: return rv_pk_is_move(p); case TGT_X86_64: return x_pk_is_move(p); } none(); return 0; }
int pk_is_acc(char *a) { switch (T->id) { case TGT_TRIVM: return tv_pk_is_acc(a); case TGT_RV64: return rv_pk_is_acc(a); case TGT_X86_64: return x_pk_is_acc(a); } none(); return 0; }
int pk_reg_use(struct pline *p, char *r) { switch (T->id) { case TGT_TRIVM: return tv_pk_reg_use(p, r); case TGT_RV64: return rv_pk_reg_use(p, r); case TGT_X86_64: return x_pk_reg_use(p, r); } none(); return -1; }
int pk_scratch(char *r) { switch (T->id) { case TGT_TRIVM: return tv_pk_scratch(r); case TGT_RV64: return rv_pk_scratch(r); case TGT_X86_64: return x_pk_scratch(r); } none(); return 0; }
int pk_live_at_end(char *r) { switch (T->id) { case TGT_TRIVM: return tv_pk_live_at_end(r); case TGT_RV64: return rv_pk_live_at_end(r); case TGT_X86_64: return x_pk_live_at_end(r); } none(); return 1; }
/* __builtin_va_first: the frame offset of a variadic function's first
 * unnamed argument (binary targets) */
long tgt_va_first(void)
{
    if (T->id == TGT_RV64) return rv_va_first();
    error("__builtin_va_first is for riscv64", 0);
    return 0;
}

int pk_add_kind(struct pline *p) { return T->id == TGT_RV64 ? rv_pk_add_kind(p) : T->id == TGT_TRIVM ? tv_pk_add_kind(p) : T->id == TGT_X86_64 ? x_pk_add_kind(p) : 0; }
int pk_reads_only(struct pline *p) { switch (T->id) { case TGT_TRIVM: return tv_pk_reads_only(p); case TGT_RV64: return rv_pk_reads_only(p); case TGT_X86_64: return x_pk_reads_only(p); } none(); return 0; }
int pk_plain_reg(char *a) { switch (T->id) { case TGT_TRIVM: return tv_pk_plain_reg(a); case TGT_RV64: return rv_pk_plain_reg(a); case TGT_X86_64: return x_pk_plain_reg(a); } none(); return 0; }
