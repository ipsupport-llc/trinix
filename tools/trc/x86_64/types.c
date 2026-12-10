/* types.c - x86-64's data model and constants (target.c reaches these
 * through tgt_*; docs/PORT-X86-64.md §2).
 *
 * LP64 like riscv64's (tools/trc/rv64/types.c), one change: char is
 * signed (the System V AMD64 psABI), so char and signed char are one
 * object. Constants are folded exactly in cvals, modulo the type's
 * width, whatever the host. float and double are IEEE binary32 and
 * binary64 (long double is double); their constants fold in
 * tools/trc/bfconv.c.
 */
#include "../trc.h"
#include "x86_64.h"

static struct type *ty_schar, *ty_short, *ty_long, *ty_ulong, *ty_bool;

static struct type *int_type(int kind, long size, int ct, int rank, int uns, int prec)
{
    struct type *t = new_type(kind, size);
    t->ct = ct;
    t->rank = rank;
    t->uns = uns;
    t->prec = prec;
    return t;
}

void x_types(void)
{
    ty_void = new_type(TY_VOID, 1);
    ty_uchar = int_type(TY_CHAR, 1, CT_UCHAR, 2, 1, 8);
    ty_schar = int_type(TY_CHAR, 1, CT_SCHAR, 2, 0, 7);
    ty_char = ty_schar;                       /* char is signed (psABI) */
    ty_byte = ty_uchar;                       /* __uint8 */
    ty_bool = int_type(TY_INT, 1, CT_BOOL, 1, 1, 1);
    ty_short = int_type(TY_INT, 2, CT_SHORT, 3, 0, 15);
    ty_ushort = int_type(TY_INT, 2, CT_USHORT, 3, 1, 16);
    ty_int = int_type(TY_INT, 4, CT_INT, 4, 0, 31);
    ty_uint = int_type(TY_INT, 4, CT_UINT, 4, 1, 32);
    ty_long = int_type(TY_INT, 8, CT_LONG, 5, 0, 63);
    ty_ulong = int_type(TY_INT, 8, CT_ULONG, 5, 1, 64);
    ty_llong = int_type(TY_INT, 8, CT_LLONG, 6, 0, 63);
    ty_ullong = int_type(TY_INT, 8, CT_ULLONG, 6, 1, 64);
    ty_float = new_type(TY_FLOAT, 4);
    ty_double = new_type(TY_FLOAT, 8);
}

struct type *x_ctype(int ct)
{
    switch (ct) {
    case CT_BOOL: return ty_bool;
    case CT_CHAR: case CT_SCHAR: return ty_schar;
    case CT_UCHAR: return ty_uchar;
    case CT_SHORT: return ty_short;
    case CT_USHORT: return ty_ushort;
    case CT_UINT: return ty_uint;
    case CT_LONG: return ty_long;
    case CT_ULONG: return ty_ulong;
    case CT_LLONG: return ty_llong;
    case CT_ULLONG: return ty_ullong;
    }
    return ty_int;
}

/* the width and signedness constants of type t are kept in */
static int bits_of(struct type *t) { return t->kind == TY_PTR ? 64 : t->size >= 8 ? 64 : (int)t->size * 8; }
static int uns_of(struct type *t) { return t->kind == TY_PTR || t->uns; }

/* the constant v converted to type to */
void x_convert_cv(struct cval *v, struct type *to)
{
    if (to->kind == TY_INT && to->ct == CT_BOOL) { cv_set(v, !cv_iszero(v)); return; }
    if (to->kind == TY_INT || to->kind == TY_CHAR || to->kind == TY_ENUM || to->kind == TY_PTR)
        cv_wrap(v, v, bits_of(to), uns_of(to));
}

/* r = a op b in type t (a comparison: t is the operands' type), modulo
 * t's width; 0 when it cannot be folded (division by zero, a shift by
 * the width or more) */
int x_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r)
{
    struct cval x, y, m;
    int bits = bits_of(t), uns = uns_of(t);
    long k = 0;
    if (op >= OP_EQ && op <= OP_GE) {
        int c = cv_cmp(a, b, uns);
        cv_set(r, op == OP_EQ ? c == 0 : op == OP_NE ? c != 0 : op == OP_LT ? c < 0 :
                  op == OP_LE ? c <= 0 : op == OP_GT ? c > 0 : c >= 0);
        return 1;
    }
    cv_wrap(&x, a, bits, uns);
    if (op == OP_SHL || op == OP_SHR) {
        if (!cv_get(b, &k) || k < 0 || k >= bits) return 0;
    } else cv_wrap(&y, b, bits, uns);
    switch (op) {
    case OP_ADD: cv_add(r, &x, &y); break;
    case OP_SUB: cv_sub(r, &x, &y); break;
    case OP_MUL: cv_mul(r, &x, &y); break;
    case OP_DIV: if (!cv_div(r, &m, &x, &y, uns)) return 0; break;
    case OP_MOD: if (!cv_div(&m, r, &x, &y, uns)) return 0; break;
    case OP_SHL: cv_shl(r, &x, k); break;
    case OP_SHR: cv_shr(r, &x, k, uns); break;
    case OP_AND: cv_and(r, &x, &y); break;
    case OP_OR: cv_or(r, &x, &y); break;
    case OP_XOR: cv_xor(r, &x, &y); break;
    default: return 0;
    }
    cv_wrap(r, r, bits, uns);
    return 1;
}

/* does the (non-negative) literal value c fit type t? */
static int fits(struct cval *c, struct type *t)
{
    struct cval lim;
    int bits = bits_of(t) - (t->uns ? 0 : 1);
    if (bits >= 64) return 1;
    cv_set(&lim, 1);
    cv_shl(&lim, &lim, bits);
    return cv_cmp(c, &lim, 1) < 0;
}

/* an integer literal's type, C11 6.4.4.1: the first of the list for its
 * suffix (U, L or LL: longs 1 or 2) and base that holds its value */
struct type *x_lit_type(struct node *n, int uns, int longs, int dec)
{
    struct type *list[6];
    int k = 0;
    struct cval c;
    num_cval(n, &c);
    if (!uns && !longs) list[k++] = ty_int;
    if (!longs && (uns || !dec)) list[k++] = ty_uint;
    if (longs <= 1 && !uns) list[k++] = ty_long;
    if (longs <= 1 && (uns || !dec)) list[k++] = ty_ulong;
    if (!uns) list[k++] = ty_llong;
    list[k++] = ty_ullong;
    for (int i = 0; i < k; i++) if (fits(&c, list[i])) return list[i];
    return ty_ullong;
}

/* a string literal's code points as bytes, in place: UTF-8, and a raw
 * byte for an escape that names one (RAW_BYTE) */
int x_str_units(long *s, int n, int cap)
{
    long *b = xalloc((4 * (long)n + 1) * sizeof(long));
    int k = 0;
    for (int i = 0; i < n; i++) {
        long c = s[i];
        if (c >= RAW_BYTE) b[k++] = c - RAW_BYTE;
        else if (c >= 0 && c < 128) b[k++] = c;
        else if (c < 0) b[k++] = (c % 256 + 256) % 256;
        else {
            int more = c >= 65536 ? 3 : c >= 2048 ? 2 : 1;
            long d = 1;
            for (int j = 0; j < more; j++) d = d * 64;
            b[k++] = (more == 3 ? 240 : more == 2 ? 224 : 192) + c / d;
            while (more-- > 0) {
                d = d / 64;
                b[k++] = 128 + c / d % 64;
            }
        }
    }
    if (k >= cap) fatal("string literal too long", 0);
    memcpy(s, b, k * sizeof(long));
    free(b);
    return k;
}

/* natural alignment: a scalar's size, an array's element's, a struct's
 * largest member's */
long x_align(struct type *t)
{
    if (t->kind == TY_ARRAY) return x_align(t->base);
    if (t->kind == TY_STRUCT) return t->align > 0 ? t->align : 1;
    if (t->kind == TY_VOID || t->kind == TY_FUNC || t->size < 1) return 1;
    return t->size >= 8 ? 8 : t->size;
}

/* members at their alignment; the size a multiple of the largest; a
 * union's members all at 0 */
void x_layout(struct type *t)
{
    long off = 0, max = 0, al = 1;
    for (struct member *m = t->members; m; m = m->next) {
        long a = x_align(m->ty);
        if (a > al) al = a;
        if (t->is_union) {
            m->off = 0;
            if (m->ty->size > max) max = m->ty->size;
            continue;
        }
        off = (off + a - 1) / a * a;
        m->off = off;
        off += m->ty->size;
    }
    if (t->is_union) off = max;
    t->size = (off + al - 1) / al * al;
    t->align = al;
    t->complete = 1;
}
