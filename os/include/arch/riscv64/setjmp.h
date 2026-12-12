/* setjmp.h for riscv64 (docs/ARCH.md step C2; TOOLCHAIN-RV64.md §3.10):
 * sp, s0, ra and s1..s11 */
typedef long jmp_buf[14];
typedef long sigjmp_buf[14 + 2];        /* + sigsetjmp's save flag and mask */
