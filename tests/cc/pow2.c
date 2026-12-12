#include "t.h"

/* multiply, divide and take the remainder by powers of two, signed and
 * unsigned, int and long, negative dividends included: trc turns these
 * into shifts and masks, and C's rounding toward zero must survive */

static long ints[] = { 0, 1, -1, 2, -2, 3, -3, 7, -7, 8, -8, 9, -9, 255, -255, 256, -256, 1023, -1025,
                       65535, -65535, 65536, -65537, 1000000, -1000000, 2047, -2049, 12345, -12345 };
/* long is one word on trivm and 64 bits on riscv64: the wide cases are
 * long long, which is 64 bits on both */
static long long longs[] = { 0, 1, -1, 4095, -4097, 1048575, -1048577, 1099511627775LL, -1099511627777LL,
                             123456789012LL, -123456789012LL };

static long long hash;
static void mix(long long v) { hash = (hash * 31 + v) % 1000000007LL; }

#define INTS(k) do { \
    for (unsigned j = 0; j < sizeof ints / sizeof ints[0]; j++) { \
        int x = (int)ints[j]; \
        mix(x / (1 << k)); mix(x % (1 << k)); \
        if (x > -1024 && x < 1024) mix(x * (1 << k)); \
        unsigned u = x < 0 ? (unsigned)-x : (unsigned)x; \
        mix((long)(u / (1u << k))); mix((long)(u % (1u << k))); \
    } \
} while (0)

#define LONGS(k) do { \
    for (unsigned j = 0; j < sizeof longs / sizeof longs[0]; j++) { \
        long long x = longs[j]; \
        mix(x / (1LL << k)); mix(x % (1LL << k)); \
        if (x > -1048576 && x < 1048576) mix(x * (1LL << k)); \
        unsigned long long u = x < 0 ? (unsigned long long)-x : (unsigned long long)x; \
        mix((long long)(u / (1ULL << k))); mix((long long)(u % (1ULL << k))); \
    } \
} while (0)

int main(void)
{
    INTS(1); INTS(2); INTS(3); INTS(4); INTS(7); INTS(8); INTS(11); INTS(12); INTS(15); INTS(16);
    show("ints", hash);
    hash = 0;
    LONGS(1); LONGS(3); LONGS(8); LONGS(11); LONGS(12); LONGS(13); LONGS(20); LONGS(24); LONGS(32);
    show("longs", hash);
    int m = -13;
    show("neg div 4", m / 4);
    show("neg mod 4", m % 4);
    show("neg div 8 long", -100L / 8);
    long w = -77; unsigned long uw = 77;
    show("long div 4", w / 4);
    show("long mod 16", w % 16);
    show("ulong div 8", (long)(uw / 8));
    show("neg mod 4096", -5000 % 4096);
    return 0;
}
