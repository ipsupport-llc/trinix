/* isa.h - trivm ISA v2 opcodes and machine constants (see docs/ISA.md). */
#ifndef ISA_H
#define ISA_H

enum {
    OP_ILL = 0, OP_HALT = 1, OP_TRAP = 2, OP_RFE = 3, OP_WFI = 4, OP_NOP = 5,
    OP_ADD = 10, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_SHL, OP_CMP,
    OP_TMIN, OP_TMAX, OP_TMUL, OP_TSUM, OP_TDOT,
    OP_ADDI = 30, OP_MULI, OP_DIVI, OP_MODI, OP_SHLI, OP_CMPI, OP_TEXT, OP_TINS,
    OP_LUI = 40, OP_MOVI,
    OP_LDT = 50, OP_STT, OP_LDW, OP_STW, OP_CAS,
    OP_LDTX, OP_STTX, OP_LDWX, OP_STWX,     /* 55..58: base + index (x3 for words) + disp */
    OP_B = 60, OP_JALR,
    OP_FADD = 70, OP_FSUB, OP_FMUL, OP_FDIV, OP_FCMP, OP_FCVTIF, OP_FCVTFI,
    OP_FNEG, OP_FSQRT,
    OP_DADD = 80, OP_DSUB, OP_DMUL, OP_DDIV, OP_DCMP, OP_DCVTID, OP_DCVTDI,
    OP_DCVTFD, OP_DCVTDF, OP_DNEG, OP_DSQRT,
    OP_MAX = 121
};

/* field positions (trit index of the lowest trit) */
#define F_OP   22
#define F_RD   17
#define F_RS1  12
#define F_RS2  7
#define F_COND 17
#define W_REG  5
#define W_IMM  12      /* I-type immediate */
#define W_UIMM 17      /* U-type immediate and B-type offset */
#define W_XIMM 7       /* indexed loads and stores: the displacement, trits 0..6 */

/* branch condition trits */
#define COND_LT  0
#define COND_EQ  1
#define COND_GT  2
#define COND_LNK 3

#define REG_SP 24
#define REG_FP 25
#define REG_LR 26

/* exception causes */
enum { EXC_SYSCALL = 1, EXC_IRQ, EXC_PFLT_R, EXC_PFLT_W, EXC_ILLEGAL,
       EXC_DIV0, EXC_PRIV, EXC_ALIGN };

/* device / control registers (negative addresses) */
enum {
    R_CON_OUT = -1, R_CON_STAT = -2, R_CON_IN = -3, R_CON_ROWS = -4, R_CON_COLS = -5,
    R_CON_TTY = -6, R_CON_MODE = -7,
    R_BLK_CMD = -10, R_BLK_SECT = -11, R_BLK_BUF = -12, R_BLK_STAT = -13,
    R_BLK_SIZE = -14,
    R_IE = -20, R_IPEND = -21, R_IACK = -22,
    R_MEMSZ = -30,
    R_TVEC = -40, R_EPC = -41, R_ECAUSE = -42, R_EVAL = -43, R_ESTAT = -44,
    R_SCRATCH0 = -45, R_SCRATCH1 = -46,
    R_PTBR = -50, R_PTLEN = -51,
    R_HARTID = -52, R_NHARTS = -53, R_IPI = -54, R_HART_PC = -55, R_HART_START = -56,
    R_TMR = -60, R_CLOCK = -61, R_RTC = -62,
    R_INSTRET = -63, R_UINSTRET = -64, R_IDLEMS = -65, R_HOSTINFO = -66, R_BOOTARGS = -67,
    R_ENTROPY = -68,
    R_MON_FREE = -70, R_MON_NPROC = -71,
    R_NET_MACLO = -80, R_NET_MACHI = -81, R_NET_TXADDR = -82, R_NET_TXLEN = -83,
    R_NET_RXADDR = -84, R_NET_RXLEN = -85, R_NET_RXCTL = -86, R_NET_STAT = -87
};

enum { IRQ_TIMER = 1, IRQ_CON = 2, IRQ_IPI = 3, IRQ_NET = 4, IRQ_POWER = 5, IRQ_N = 6 };

#define PAGE_TRYTES  2187          /* 3^7 */
#define SECT_WORDS   729           /* one sector = one page */
#define P9           19683LL       /* 3^9: tryte modulus */
#define P12          531441LL      /* 3^12: LUI scale */

#endif
