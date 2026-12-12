/* time.c - the time module: whole seconds in Tryton v1 (no floats). */
#include "ty.h"
char *time_names[] = { "time", "monotonic", "sleep", 0 };
Type *time_call(char *f, Node *n, Buf *o)
{
    int nkw, na = countargs(n->b, &nkw), count = 0;
    Type *ret = T_INT;
    char *fmt = 0;
    if (!strcmp(f, "time")) fmt = "ty_time()";
    else if (!strcmp(f, "monotonic")) fmt = "ty_monotonic()";
    else if (!strcmp(f, "sleep")) { count = 1; fmt = "ty_sleep(%0)"; ret = T_NONE; }
    if (!fmt) err(n->line, "unknown time function %s", f);
    if (nkw) err(n->line, "time.%s takes positional arguments", f);
    nargs(n, f, na, count, count);
    Op ops[1];
    if (count) { gop(&ops[0], n->b, 0); need(n, ops[0].t, T_INT, f); }
    callf(o, fmt, ops, count);
    return ret;
}
