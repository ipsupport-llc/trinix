/* restrict.c - the restrict qualifier after a pointer's '*': in a member,
 * parameters, a local, a cast and sizeof (bc's sources have them all). */
#include "t.h"
struct S { char *restrict p; int n; };
static int same(const char *restrict a, const char *__restrict b) { return a == b; }
int main(void)
{
    char c = 'x';
    struct S s;
    char *restrict q = &c;
    s.p = q;
    s.n = 3;
    show("member", *s.p + s.n);
    show("params", same(s.p, (char *restrict)q));
    show("sizeof", sizeof(char *restrict) == sizeof(char *));
    return 0;
}
