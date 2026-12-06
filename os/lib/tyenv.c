/* tyenv.c - closure environments of nested functions (os/include/tryton.h,
 * docs/TRYTON.md). An environment has one word a value and a link to
 * the enclosing one; it is scanned like a list, so captured references
 * stay alive exactly as the frame that uses them does. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tryton.h>

/* nested functions' environments (docs/TRYTON.md): n cells and a link
 * to the enclosing one. They are scanned, so a captured list or string
 * stays alive exactly as the frame that uses it does. */
TyEnv *ty_envnew(long n, TyEnv *up)
{
    TyEnv *e = ty_gcalloc(sizeof(TyEnv) + (n > 1 ? n - 1 : 0) * sizeof(TyWord));
    e->up = up;
    e->n = n;
    return e;
}

TyEnv *ty_envup(TyEnv *e, long n)
{
    while (n-- > 0) e = e->up;
    return e;
}

