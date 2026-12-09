/* stdnoreturn.h - C11's noreturn, for a compiler that says it is C11
 * (trc does not: awk.h then defines noreturn empty); trinix's libc has
 * no such header. trinix's own file. */
#ifndef _STDNORETURN_H
#define _STDNORETURN_H
#define noreturn _Noreturn
#endif
