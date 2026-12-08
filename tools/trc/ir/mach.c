/* ir/mach.c - what is machine in the IR, as one table per byte-machine
 * target (struct ir_target, ir.h): the register numbers and classes,
 * the calling convention, the frame hooks of the text back end, the
 * immediate range, and emission. Lowering, the passes and the
 * allocator read the table (IRT, picked in ir_begin) and name no
 * machine fact of their own; the emitters (emit_rv.c, emit_x86.c)
 * are the targets' own.
 *
 * riscv64's table is its back end's facts as they were when the IR
 * was riscv64-only: x0..x31 (t6 kept for large offsets), a0..a7, the
 * frame of rv64/frame.c off s0, a 12-bit immediate. x86-64's is the
 * System V AMD64 shape of x86_64/: encodings rax=0..r15=15, args
 * rdi, rsi, rdx, rcx, r8, r9, results rax:rdx, the frame off rbp;
 * r10 and r11 are kept from the allocator (emission's scratch and
 * the frame code's own, as in x86_64/frame.c), and the zero register
 * is the IR_XZERO pseudo. Its immediate range stays riscv64's for
 * now: folding then only makes forms both machines have.
 */
#include "../trc.h"
#include "../rv64/rv64.h"
#include "../x86_64/x86_64.h"
#include "ir.h"

const struct ir_target *IRT;

int ir_fits_imm(long v) { return v >= IRT->imm_lo && v <= IRT->imm_hi; }

static int no_extra(struct ins *p, int *d) { (void)p; (void)d; return 0; }

/* x86-64: a division or remainder writes rax and rdx whatever its
 * operands, a shift by a register writes rcx (the count goes there) */
static int x_extra(struct ins *p, int *d)
{
    if (p->op != I_BIN) return 0;
    if (p->sub == OP_DIV || p->sub == OP_MOD) { d[0] = RAX; d[1] = RDX; return 2; }
    if (p->sub == OP_SHL || p->sub == OP_SHR) { d[0] = RCX; return 1; }
    return 0;
}

static const int rv_colours[] = { 5, 6, 7, 28, 29, 30, 17, 16, 15, 14, 13, 12, 11, 10,   /* t0..t5, a7..a0 */
                                  9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 };          /* s1..s11 */
static const int rv_clobbered[] = { 1, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 28, 29, 30, 31 };
static const int rv_csaved[] = { 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 };

static const struct ir_target rv_target = {
    0, RSP, RS0, RT6,
    { 10, 11, 12, 13, 14, 15, 16, 17 }, 8,
    { RA0, RA1 },
    rv_colours, 25,
    rv_clobbered, 16,
    rv_csaved, 11,
    -2048, 2047, 0,
    rv_size, rv_uns, rv_is_aggr, rv_align, rv_const_rep, rv_cmp_operands,
    rv_temp, rv_note_out, rv_sret_home, rv_frame_sa, rv_frame_out,
    rv_frame_variadic, rv_frame_bigp, rv_frame_ptype,
    no_extra, ir_emit_rv
};

/* caller-saved first, the argument registers late among them (as
 * riscv64's table): rax, rcx, rdx, rsi, rdi, r8, r9, then the
 * callee-saved rbx, r12..r15. r10, r11 are not allocatable. */
static const int x_colours[] = { RAX, RCX, RDX, RSI, RDI, R8R, R9R, RBX, 12, 13, 14, 15 };
static const int x_clobbered[] = { RAX, RCX, RDX, RSI, RDI, R8R, R9R, XT0, XT1 };
static const int x_csaved[] = { RBX, 12, 13, 14, 15 };

static const struct ir_target x_target = {
    IR_XZERO, XRSP, RBP, XT1,
    { RDI, RSI, RDX, RCX, R8R, R9R }, 6,
    { RAX, RDX },
    x_colours, 12,
    x_clobbered, 9,
    x_csaved, 5,
    -2048, 2047, 1,
    x_size, x_uns, x_is_aggr, x_align, x_const_rep, x_cmp_operands,
    x_temp, x_note_out, x_sret_home, x_frame_sa, x_frame_out,
    x_frame_variadic, x_frame_bigp, x_frame_ptype,
    x_extra, ir_emit_x86
};

void ir_mach_init(void)
{
    switch (T->id) {
    case TGT_RV64: IRT = &rv_target; return;
    case TGT_X86_64: IRT = &x_target; return;
    }
    fatal("internal: the IR has no table for the target", T->name);
}
