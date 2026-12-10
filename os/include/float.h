#ifndef _FLOAT_H
#define _FLOAT_H
/* the machine's (docs/ARCH.md step C2), chosen as
 * os/kernel/kernel.h chooses machine.h */
#if defined(__trivm__)
#include "arch/trivm/float.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/float.h"
#elif defined(__riscv)
#include "arch/riscv64/float.h"
#elif defined(__x86_64__)
#include "arch/x86_64/float.h"
#else
#error "trinix: unknown machine"
#endif
#endif
