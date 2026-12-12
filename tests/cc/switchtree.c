#include "t.h"

/* switches with more than eight cases on a signed value: trc dispatches
 * them by a binary search over the sorted case values (stmt.c). Cases out
 * of order, sparse, negative and large, fall-through, default in the
 * middle, a case on the search's split points, and values between and
 * beyond every case. */
static long big(long v)
{
    long r = 0;
    switch (v) {
    case 900: r += 9;
    case -5: r += 5; break;
    case 17: return 17;
    case 3: r = 3; break;
    default: r = -1; break;
    case -1000000: return -1000000;
    case 0: return 100;
    case 42: case 43: case 44: r = 40; break;
    case 1000000007: return 7;
    case -7: r = 70;
    case 8: r += 8; break;
    case 99: return 99;
    case 123456: return 6;
    case -123456: return -6;
    case 50: r = 50; break;
    }
    return r;
}

static int small_int(int v)
{
    switch (v) {
    case 1: return 10; case 2: return 20; case 4: return 40; case 8: return 80;
    case 16: return 160; case 32: return 320; case 64: return 640;
    case -1: return -10; case -2: return -20; case -4: return -40;
    }
    return 0;
}

static char chr(char c)
{
    switch (c) {
    case 'a': return 'A'; case 'e': return 'E'; case 'i': return 'I';
    case 'o': return 'O'; case 'u': return 'U'; case 'y': return 'Y';
    case '0': return '#'; case '9': return '#'; case ' ': return '_';
    case '-': return '+';
    default: return c;
    }
}

int main(void)
{
    static long probe[] = { -2000000, -1000000, -999999, -123457, -123456, -123455, -8, -7, -6,
        -5, -4, -1, 0, 1, 2, 3, 4, 7, 8, 9, 16, 17, 18, 41, 42, 43, 44, 45, 49, 50, 51,
        98, 99, 100, 899, 900, 901, 123455, 123456, 123457, 1000000006, 1000000007,
        1000000008, 2000000000 };
    long sum = 0;
    for (int i = 0; i < (int)(sizeof probe / sizeof probe[0]); i++) {
        long r = big(probe[i]);
        pnum(r);
        putchar(' ');
        sum = (sum * 31 + r % 1000) % 1000003;
    }
    putchar('\n');
    for (int v = -6; v <= 70; v++) sum = (sum * 7 + small_int(v)) % 1000003;   /* no overflow: long's width differs by machine */
    pnum(sum);
    putchar('\n');
    for (char *s = "hello, a quiet y-axis 0 to 9"; *s; s++) putchar(chr(*s));
    putchar('\n');
    return 0;
}
