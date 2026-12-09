# stdin: x
# stdin-eof-after: 150
# coniack.s - the end of input taken between the handler's CON_STAT
# and its IACK keeps the console's IRQ (docs/ISA-RV64.md, IACK): the
# input comes at once, its end 150 ms later (# stdin-eof-after); the
# handler, having read all there was (CON_STAT 0), waits 400 ms before
# its IACK, so the emulator takes the end of input meanwhile. With an
# IACK that cleared the IRQ regardless, the WFI below had nothing left
# to wake it (exit 71); here the IRQ stays, the handler runs again and
# sees the end (-1).
#include "util.h"
        .text
        .globl _start
_start:
        la sp, stack_top
        la t0, handler
        csrw mtvec, t0
        li t0, 1 << 9                   # SEIE
        csrs mie, t0
        csrsi mstatus, 8
        li s1, 0
1:      wfi
        beqz s1, 1b
        la a0, eof
        call puts
        EXIT(0)

        .align 2
handler:
1:      li t1, CON_STAT
        ld t0, 0(t1)
        bltz t0, 3f
        beqz t0, 2f
        li t1, CON_IN
        ld t0, 0(t1)
        li t1, CON_OUT
        sd t0, 0(t1)
        j 1b
2:      li t1, MTIME                    # nothing now: wait 400 ms (10 MHz) before the IACK
        ld t2, 0(t1)
        li t3, 4000000
        add t2, t2, t3
4:      ld t0, 0(t1)
        bltu t0, t2, 4b
        j 5f
3:      li s1, 1
5:      li t1, IACK
        li t0, 2
        sd t0, 0(t1)
        mret

UTIL_ROUTINES

        .data
eof:    .asciz "eof\n"
        .align 4
stack:  .zero 512
stack_top:
