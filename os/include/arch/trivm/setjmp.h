/* setjmp.h for trivm (docs/ARCH.md step C2): sp, fp, the return
 * address and the 14 callee-saved registers (os/lib/arch/trivm/sys.tas) */
typedef long jmp_buf[17];
typedef long sigjmp_buf[17 + 2];        /* + sigsetjmp's save flag and mask */
