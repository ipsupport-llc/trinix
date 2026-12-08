#ifndef _SETJMP_H
#define _SETJMP_H
/* the machine's jmp_buf (docs/ARCH.md step C2), chosen as
 * os/kernel/kernel.h chooses machine.h */
#if defined(__trivm__)
#include "arch/trivm/setjmp.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/setjmp.h"
#elif defined(__riscv)
#include "arch/riscv64/setjmp.h"
#elif defined(__x86_64__)
#include "arch/x86_64/setjmp.h"
#else
#error "trinix: unknown machine"
#endif
int setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);
/* sigsetjmp(env, save): setjmp that, when save is not 0, also keeps the
 * signal mask, which siglongjmp then puts back (leaving a handler by
 * siglongjmp unblocks its signal). setjmp and longjmp leave the mask
 * alone. env's last two words hold the flag and the mask */
void __sigjmp_save(sigjmp_buf env, int save);
#define sigsetjmp(env, save) (__sigjmp_save((env), (save)), setjmp(env))
void siglongjmp(sigjmp_buf env, int val);
#define _setjmp(env) setjmp(env)
#define _longjmp(env, val) longjmp(env, val)
#endif
