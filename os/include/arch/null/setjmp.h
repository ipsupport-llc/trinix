/* setjmp.h for the null machine (tests/arch/clang.sh, docs/ARCH.md
 * step C2): room for a binary machine's callee-saved registers */
typedef long jmp_buf[32];
typedef long sigjmp_buf[32 + 2];        /* + sigsetjmp's save flag and mask */
