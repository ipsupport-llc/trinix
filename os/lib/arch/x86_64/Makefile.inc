# os/lib/arch/x86_64/Makefile.inc - x86-64's part of libc and of
# linking programs (the Makefile includes it for TARGET=x86_64).
# Programs are linked at 0x10000 (UTEXT).
# Hand-written assembly: system call stubs, the libm functions that
# are one SSE instruction (fpu), the string moves (memops) and the
# CPUID instruction (cpuid, the asm half of <cpuid.h>).
LIBC_ASM      = sys fpu memops cpuid aesni sha256ni ghashx ltmx86
PROG_LDFLAGS  = -b 65536
# trivm's own parts of the C list: its trc helpers (rt64, fp) and its
# ternary float conversions (tfconv). x86-64's own: the IEEE
# conversions it shares with trc (tools/trc/bfconv.c), the rest of
# libm and the float glue, shared with riscv64 (same LP64 model,
# bit patterns in integer registers).
LIBC_SKIP     = rt64 fp tfconv
LIBC_MORE     = bfconv mathexp mathtrig cpufeat

$(OSO)/lib/crypt.tas: os/lib/arch/x86_64/sha512.h
