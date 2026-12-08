#include "../../cc/t.h"
#include <stdarg.h>

/* va_start after a named struct parameter of more than 16 bytes (passed
 * by address, copied into the frame): the unnamed arguments start in the
 * slot after it, not after the copy */
struct big { long v[4]; };
struct two { long a, b; };

static long after_big(struct big b, ...)
{
    va_list ap;
    va_start(ap, b);
    long x = va_arg(ap, long), y = va_arg(ap, long);
    va_end(ap);
    return b.v[0] + b.v[3] * 10 + x * 100 + y * 1000;
}

static long after_two(int k, struct two t, ...)
{
    va_list ap;
    va_start(ap, t);
    long s = 0;
    for (int i = 0; i < k; i++) s = s * 10 + va_arg(ap, long);
    va_end(ap);
    return s * 100 + t.a + t.b;
}

static long after_int(int n, ...)
{
    va_list ap;
    va_start(ap, n);
    long s = 0;
    for (int i = 0; i < n; i++) s += va_arg(ap, long) * (i + 1);
    va_end(ap);
    return s;
}

int main(void)
{
    struct big b = { { 1, 2, 3, 4 } };
    struct two t = { 5, 6 };
    show("big", after_big(b, 7L, 8L));
    show("two", after_two(3, t, 1L, 2L, 3L));
    show("int", after_int(9, 1L, 2L, 3L, 4L, 5L, 6L, 7L, 8L, 9L));
    return 0;
}
