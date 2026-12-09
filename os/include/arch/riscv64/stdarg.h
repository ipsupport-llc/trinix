/* stdarg.h for riscv64 (docs/ARCH.md step C2; trc's psABI calls,
 * docs/TOOLCHAIN-RV64.md §3.2): a variadic function stores a0..a7 just
 * below its stack arguments, so the arguments are a row of 8-byte
 * slots and va_list is a plain pointer. */
typedef char *va_list;
#define __va_size(t) ((sizeof(t) + 7) / 8 * 8)
/* the compiler knows where the first unnamed argument is: after a
 * struct of more than 16 bytes, passed by address and copied into the
 * frame, &last + its size is not that place (&last keeps the parameters
 * in memory, as before) */
#define va_start(ap, last) ((void)&(last), (ap) = __builtin_va_first())
#define va_arg(ap, type) (*(type *)(((ap) += __va_size(type)) - __va_size(type)))
#define va_end(ap) ((ap) = 0)
#define va_copy(d, s) ((d) = (s))
