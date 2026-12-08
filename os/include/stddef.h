#ifndef _STDDEF_H
#define _STDDEF_H
#define NULL ((void *)0)
/* the machine's (docs/ARCH.md step C2), chosen as
 * os/kernel/kernel.h chooses machine.h */
#if defined(__trivm__)
#include "arch/trivm/stddef.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/stddef.h"
#elif defined(__riscv)
#include "arch/riscv64/stddef.h"
#elif defined(__x86_64__)
#include "arch/x86_64/stddef.h"
#else
#error "trinix: unknown machine"
#endif
#endif
