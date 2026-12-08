#include "t.h"

/* more switches in one function than the back ends' tables once held
 * (64): every case value must still wrap to the switch's own type (an
 * unsigned int case 4294967295 is -1 in a register, as the value is) */
#define S r += sw(u)
static unsigned sw_u;
static long sw(unsigned u)
{
    switch (u) { case 4294967295u: return 1; default: return 0; }
}

static long many(unsigned u)
{
    long r = 0;
#define TEN \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; } \
    switch (u) { case 4294967295u: r += 1; break; default: break; }
    TEN TEN TEN TEN TEN TEN TEN
    return r;
}

int main(void)
{
    sw_u = 4294967295u;
    show("many", many(sw_u));
    show("one", sw(sw_u));
    return 0;
}
