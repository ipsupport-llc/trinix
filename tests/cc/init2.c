#include "t.h"

struct pt { int x, y; };
struct rec { char *name; int vals[3]; struct pt p; };
static char esc[] = { ['n'] = 10, ['t'] = 9, ['z'] = 26 };
struct rec table[] = {
    { .name = "a", .vals = { 1, 2, 3 }, .p = { .y = 7 } },
    { "b", { 4, 5 }, { 8, 9 } },
    [3] = { .name = "d" },
};
int flat[2][3] = { 1, 2, 3, 4, 5, 6 };
union u { int i; char c; } uu = { .i = 77 };

static int sum(int *v, int n) { int s = 0; for (int i = 0; i < n; i++) s += v[i]; return s; }
static int px(struct pt *p) { return p->x * 10 + p->y; }

int main(void)
{
    int local[] = { 5, 6, 7, [6] = 9 };
    char msg[] = { 'h', 'i', 0 };
    struct pt q = { .y = 3, .x = 2 };
    struct rec r = { "r", { [2] = 30 } };
    show("esc", esc['n'] + esc['t'] * 100 + (int)sizeof(esc));
    show("table", (int)(sizeof(table) / sizeof(table[0])));
    show("t0", table[0].vals[2] + table[0].p.y * 10 + table[0].p.x);
    show("t1", table[1].vals[0] + table[1].vals[2] * 10 + table[1].p.x * 100);
    show("t3", table[3].name[0] + (table[2].name == 0));
    show("flat", flat[1][2] * 10 + flat[0][1]);
    show("union", uu.i);
    show("local", sum(local, (int)(sizeof(local) / sizeof(local[0]))) * 10 + (int)(sizeof(local) / sizeof(local[0])));
    pstr(msg); putchar('\n');
    show("q", q.x * 10 + q.y);
    show("r", r.vals[0] + r.vals[2]);
    show("lit", px(&(struct pt){ 4, 5 }) + sum((int[]){ 1, 2, 3 }, 3) * 100);
    struct pt *pp = &(struct pt){ .x = 1 };
    struct rec nested = (struct rec){ .p = q, .name = "n" };
    struct pt pair[] = { q, 6, 7 };
    show("nested", px(&nested.p) + nested.name[0]);
    show("pair", px(&pair[0]) * 100 + px(&pair[1]));
    show("litp", pp->x + pp->y);
    return 0;
}
