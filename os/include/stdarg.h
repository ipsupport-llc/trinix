#ifndef _STDARG_H
#define _STDARG_H
/* the machine's (docs/ARCH.md step C2), chosen as
 * os/kernel/kernel.h chooses machine.h */
#if defined(__trivm__)
#include "arch/trivm/stdarg.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/stdarg.h"
#elif defined(__riscv)
#include "arch/riscv64/stdarg.h"
#elif defined(__x86_64__)
#include "arch/x86_64/stdarg.h"
#else
#error "trinix: unknown machine"
#endif
#endif
