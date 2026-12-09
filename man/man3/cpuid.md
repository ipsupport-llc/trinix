# CPUID(3)

## NAME

cpuid, cpuid_features, cpuid_leaf - what the CPU can do beyond the baseline

## SYNOPSIS

    #include <cpuid.h>

    unsigned cpuid_features(void);
    void cpuid_leaf(unsigned leaf, unsigned subleaf, unsigned out[4]);

## DESCRIPTION

Trinix binaries for x86-64 are built for the baseline instruction
set, so code that uses a later instruction -- AES-NI, PCLMULQDQ,
SHA-NI, SSSE3, BMI2 or ADX -- must first ask whether the CPU has
it, and keep the plain code for CPUs that do not (a bare
`qemu-system-x86_64` has none of them).

**cpuid_features** returns the bits `CPUID_AES`, `CPUID_PCLMUL`,
`CPUID_SHA`, `CPUID_SSSE3`, `CPUID_BMI2` and `CPUID_ADX` for the
instructions the CPU claims. It probes once and caches the answer.
On the other machines it returns 0. Code that also uses SSSE3's
`PSHUFB` beside its own instruction tests `CPUID_SSSE3` too.

**cpuid_leaf** is the raw CPUID instruction: *leaf* and *subleaf*
go in, and eax, ebx, ecx and edx come back in *out*[0] to *out*[3].
It exists on x86-64 only.

CPUID needs no privilege, and the kernel saves the whole SSE
register set, so SSE-width instructions need nothing from the
kernel. AVX is not usable from user space: the kernel does not
save the upper halves of the registers.

## STANDARDS

A trinix extension, x86-64 only.

## SEE ALSO

hier(7); the same features are named in the flags line of
/proc/cpuinfo
