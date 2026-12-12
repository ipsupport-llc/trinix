/* cpufeat.c - x86-64: cpuid_features() (<cpuid.h>), the cached
 * probe behind every use of an instruction outside the baseline.
 * Two threads racing the first call write the same bits, so the
 * cache needs no lock. */
#include <cpuid.h>

static unsigned feats;
static int probed;

unsigned cpuid_features(void)
{
    unsigned r[4], f = 0, max;

    if (probed) return feats;
    cpuid_leaf(0, 0, r);
    max = r[0];
    if (max >= 1) {
        cpuid_leaf(1, 0, r);
        if ((r[2] >> 1) & 1) f |= CPUID_PCLMUL;            /* ecx bit 1 */
        if ((r[2] >> 9) & 1) f |= CPUID_SSSE3;           /* ecx bit 9 */
        if ((r[2] >> 25) & 1) f |= CPUID_AES;        /* ecx bit 25 */
    }
    if (max >= 7) {
        cpuid_leaf(7, 0, r);
        if ((r[1] >> 8) & 1) f |= CPUID_BMI2;            /* ebx bit 8 */
        if ((r[1] >> 19) & 1) f |= CPUID_ADX;          /* ebx bit 19 */
        if ((r[1] >> 29) & 1) f |= CPUID_SHA;       /* ebx bit 29 */
    }
    feats = f;
    probed = 1;
    return f;
}
