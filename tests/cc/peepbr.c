#include "t.h"

/* the peephole pass and a branch that tests the accumulator: a load
 * into the accumulator, its move into a register variable and a test of
 * the accumulator must keep the test on the loaded value (malloc's
 * `(p = small[n]) != 0` once lost it), and a value saved in a scratch
 * register must survive a floating-point move that writes the
 * accumulator (f++ as an expression) */

struct node { struct node *next; long v; };
static struct node n3 = { 0, 3 }, n2 = { &n3, 2 }, n1 = { &n2, 1 };
static struct node *small[8] = { 0, &n1, 0, &n2, 0, 0, &n3, 0 };

static long pick(int w)
{
    struct node *p;
    if (w < 8 && (p = small[w]) != 0) return p->v * 10 + w;
    return -w;
}

static long walk(struct node **pp)
{
    struct node *p;
    long s = 0;
    for (; (p = *pp) != 0; pp = &p->next) s = s * 10 + p->v;
    return s;
}

int main(void)
{
    long s = 0;
    for (int w = 0; w < 10; w++) s = s * 7 + pick(w);
    show("pick", s);
    struct node *h = &n1;
    show("walk", walk(&h));
    float f = 4, g;
    g = f++;
    show("fpost", (long)g * 100 + (long)f);
    double d = 2.5, e;
    e = d--;
    show("dpost", (long)(e * 10) * 100 + (long)(d * 10));
    return 0;
}
