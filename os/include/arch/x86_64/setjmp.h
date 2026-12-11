/* setjmp.h for x86-64 (docs/ARCH.md step C2): rsp, rbp, the return
 * address and the register homes rbx, r12..r15, with room to spare */
typedef long jmp_buf[14];
typedef long sigjmp_buf[14 + 2];        /* + sigsetjmp's save flag and mask */
