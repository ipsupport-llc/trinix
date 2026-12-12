/* cpuid.h - what the CPU can do beyond the x86-64 baseline.
 *
 * Binaries are built for the x86-64 baseline (no CPU level above v1 is
 * required), so an
 * instruction outside it (AES-NI, PCLMULQDQ, SHA-NI, SSSE3's PSHUFB,
 * BMI2, ADX) may only run behind this probe, with the plain code kept
 * for CPUs without it - a bare qemu64 has none of them. CPUID is not
 * privileged and the kernel saves the whole SSE state, so user code
 * needs nothing from the kernel to use SSE-width instructions; AVX
 * stays out, as the kernel does not save the upper halves.
 *
 * cpuid_features() probes once and caches the answer; every later
 * call is a load. On the other machines it is 0. A feature bit says
 * the CPUID leaf claims the instructions; an implementation that
 * also uses PSHUFB tests CPUID_SSSE3 beside its own bit.
 *
 * cpuid_leaf() is the raw instruction: leaf in eax, subleaf in ecx,
 * the four results (eax, ebx, ecx, edx) to out[0..3]. It exists on
 * x86-64 only. */
#ifndef _CPUID_H
#define _CPUID_H

#define CPUID_AES     1         /* leaf 1, ecx bit 25 */
#define CPUID_PCLMUL  2         /* leaf 1, ecx bit 1 (PCLMULQDQ) */
#define CPUID_SHA     4         /* leaf 7, ebx bit 29 (SHA-NI) */
#define CPUID_SSSE3   8         /* leaf 1, ecx bit 9 */
#define CPUID_BMI2    16        /* leaf 7, ebx bit 8 */
#define CPUID_ADX     32        /* leaf 7, ebx bit 19 */

#if defined(__x86_64__)
unsigned cpuid_features(void);
void cpuid_leaf(unsigned leaf, unsigned subleaf, unsigned out[4]);
#else
static inline unsigned cpuid_features(void) { return 0; }
#endif

#endif
