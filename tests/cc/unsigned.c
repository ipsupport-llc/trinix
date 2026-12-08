#include "t.h"
#ifdef __trivm__
typedef unsigned int u32;
typedef __uint8 u8;
#else
typedef unsigned int u32;
typedef unsigned char u8;
#endif

union pun { int i; char *p; };

#define CAT(a, b) a ## b
#define VAR(n) var_ ## n

u32 fnv(char *s)
{
    u32 h = 2166136261u;
    while (*s) { h ^= (u32)*s++; h *= 16777619u; }
    return h;
}

int main(void)
{
    u32 a = 4294967295u;
    a = a + 2;
    show("wrap", a);
    u32 b = 0;
    b--;
    show("dec", b);
    u32 c = -1;
    show("neg1", c);
    show("cmp", -1 < 0u);
    show("shr", 0x80000000u >> 31);
    show("not", ~0u);
    show("mul", (u32)123456789 * 987654321u);
    show("fnv", fnv("hello"));
    u8 x = 250;
    x += 10;
    show("u8", x);
    u8 y = 255;
    y++;
    show("u8inc", y);
    show("u8cast", (u8)300);
    int var_one = 7;
    show("paste", VAR(one) + CAT(1, 2));
    union pun p;
    p.i = 0;
    p.i = 5;
    show("union", p.i + (int)(sizeof(union pun) == sizeof(char *)));
    unsigned long m = 1;
    for (int i = 0; i < 31; i++) m = m * 2;
    show("pow", m);
    /* The unsigned count cannot change a signed constant shift's type. */
    int shift_bias = -60000000 + ((1 << 26U) >> 1U);
    show("shift_bias", shift_bias < 0);
    return 0;
}
