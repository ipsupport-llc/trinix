/* stdarg.h for x86-64 (docs/ARCH.md step C2; trc's calls,
 * docs/PORT-X86-64.md §2): a variadic function stores rdi..r9 just
 * below its stack arguments, so the arguments are a row of 8-byte
 * slots and va_list is a plain pointer. */
typedef char *va_list;
#define __va_size(t) ((sizeof(t) + 7) / 8 * 8)
#define va_start(ap, last) ((ap) = (char *)&(last) + __va_size(last))
#define va_arg(ap, type) (*(type *)(((ap) += __va_size(type)) - __va_size(type)))
#define va_end(ap) ((ap) = 0)
#define va_copy(d, s) ((d) = (s))
