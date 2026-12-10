/* x86_64.c - tas's x86-64 target: the instructions trc emits and the
 * hand-written assembly needs, in tas's own syntax (docs/PORT-X86-64.md
 * §2): upper-case Intel mnemonics, OP dst, src, memory as off(base),
 * width as a Q or L suffix (ADDQ, MOVL), the extending loads
 * MOVSBQ MOVZBQ MOVSWQ MOVZWQ MOVSLQ, a store as MOVQ off(base), reg.
 * Pseudo-instructions: LI (the shortest move of a constant, MOVABS
 * when needed), LA (LEA rip-relative), NOP, RET.
 *
 * Every jump, branch and call uses the rel32 form and a memory
 * operand's size is fixed by its displacement's value, so an
 * instruction's size never changes between passes and nothing
 * relaxes. Encodings are built by arithmetic only (the trc subset).
 * Data directives and TOB8's numbers are in tas/x86_64d.c.
 */
#include "tas.h"
#include "x86enc.h"
#include "../trc/cval.h"

void x_cnum(char *s, struct cval *v);

int x_bits32;           /* .bits32: the boot stub's 32-bit code (x86_64d.c) */

static char *greg[16] = {
    "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
    "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"
};

static void lowcase(char *d, char *s, int n)
{
    int i;
    for (i = 0; s[i] && i < n - 1; i++) d[i] = (char)tolower(s[i]);
    d[i] = 0;
}

/* a general register by its 64-bit name (its 32-bit name, eax or
 * r8d, is the same register: the mnemonic's width decides), -1 none */
static int is_reg(char *s)
{
    char b[16];
    static char *g32[16] = {
        "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
        "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"
    };
    lowcase(b, skipws(s), sizeof b);
    for (int i = 0; i < 16; i++) if (!strcmp(b, greg[i]) || !strcmp(b, g32[i])) return i;
    return -1;
}

static int x_reg(char *s)
{
    int r = is_reg(s);
    if (r < 0) die("bad register", s);
    if (x_bits32 && r >= 8) die("no such register in 32-bit code", s);
    return r;
}

/* a control register (cr0, cr2, cr3, cr4), -1 for none */
static int is_cr(char *s)
{
    char b[16];
    lowcase(b, skipws(s), sizeof b);
    if (b[0] != 'c' || b[1] != 'r' || !isdigit(b[2]) || b[3]) return -1;
    return b[2] - '0';
}

/* a segment register's number (es cs ss ds fs gs), -1 for none */
static int is_seg(char *s)
{
    char b[16];
    static char *sg[6] = { "es", "cs", "ss", "ds", "fs", "gs" };
    lowcase(b, skipws(s), sizeof b);
    for (int i = 0; i < 6; i++) if (!strcmp(b, sg[i])) return i;
    return -1;
}

static int is_xmm(char *s)
{
    char b[16];
    lowcase(b, skipws(s), sizeof b);
    if (b[0] != 'x' || b[1] != 'm' || b[2] != 'm' || !isdigit(b[3])) return -1;
    int n = atoi(b + 3);
    if (n < 16 && b[n > 9 ? 5 : 4] == 0) return n;
    return -1;
}

/* imm(reg), (reg) or reg alone; 0 when there is no register */
static int is_mem(char *s, int *r, long *off)
{
    char *lp = strrchr(s, '(');
    if (!lp) return 0;
    char *rp = strchr(lp, ')');
    if (!rp || rp[1]) die("bad memory operand", s);
    *rp = 0;
    *r = x_reg(lp + 1);
    *lp = 0;
    rtrim(s);
    if (!*skipws(s)) { *off = 0; return 1; }
    struct sym *y;
    *off = expr(s, &y);
    if (y) die("displacement must be a number", s);
    if (!x_fits(*off, -2147483648L, 2147483647L)) die("displacement out of range", s);
    return 1;
}

/* a number (or .equ) operand; 0 when it is something else */
static int is_imm(char *s, long *v)
{
    struct sym *y;
    char *p = skipws(s);
    if (!isdigit(*p) && *p != '-' && *p != '+' && *p != '\'') return 0;
    *v = expr(p, &y);
    return !y;
}

static long imm(char *s, long lo, long hi)
{
    long v;
    if (!is_imm(s, &v)) die("immediate must be a number", s);
    if (!x_fits(v, lo, hi)) die("immediate out of range", s);
    return v;
}

/* the symbol of a label or address operand, defined or declared */
static struct sym *target(char *s, long *add)
{
    struct sym *y;
    *add = expr(s, &y);
    if (!y) die("expected a symbol", s);
    if (pass == 2 && y->sec < 0 && !y->ext) die("undefined symbol", y->name);
    return y;
}

/* ---- encoding ---- */

static void B(long v) { put_unit(x_mod(v, 256)); }

static void i32(long v) { for (int i = 0; i < 4; i++) { B(v); v = x_fdiv(v, 256); } }

/* REX from w, and the high bits of the reg field and the r/m (or
 * opcode) register; emitted only when it says something, or forced
 * (a byte register like sil needs one) */
static void rex(int w, int reg, int rm, int force)
{
    long b = 64 + (w ? 8 : 0) + (reg >= 8 ? 4 : 0) + (rm >= 8 ? 1 : 0);
    if (b != 64 || force) B(b);
}

static void modrm(int mod, int reg, int rm) { B(mod * 64 + (reg % 8) * 8 + (rm % 8)); }

/* the modrm, SIB and displacement of off(base), reg the reg field */
static void mem(int reg, int base, long off)
{
    int sib = base % 8 == 4;               /* rsp, r12: a SIB with no index */
    if (off == 0 && base % 8 != 5) { modrm(0, reg, base); if (sib) B(36); return; }
    if (x_fits(off, -128, 127)) { modrm(1, reg, base); if (sib) B(36); B(off); return; }
    modrm(2, reg, base);
    if (sib) B(36);
    i32(off);
}

/* a one-byte opcode with a reg,reg or reg,mem operand pair (load
 * form: the reg field is the destination register rd) */
static void op_rm(int w, long opc, int rd, int rs, int base, long off, int ismem)
{
    rex(w, rd, ismem ? base : rs, 0);
    B(opc);
    if (ismem) mem(rd, base, off);
    else modrm(3, rd, rs);
}

/* the PC-relative field of a jump, call or lea to y+add: resolved
 * here when y is in this section, else an X_PC32 relocation */
static void pcrel(struct sym *y, long add)
{
    long v = 0;
    if (pass == 2 && y->sec == cursec) {
        v = y->off + add - (secsz[cursec] + 4);
        if (!x_fits(v, -2147483648L, 2147483647L)) die("PC-relative reference out of range", y->name);
    } else add_rel(X_PC32, y, add);
    i32(v);
}

/* condition codes, by the letter after J or SET */
static int cc(char *s)
{
    static char *names[16] = {"O", "NO", "B", "AE", "E", "NE", "BE", "A",
                              "S", "NS", "P", "NP", "L", "GE", "LE", "G"};
    if (!strcmp(s, "Z")) return 4;
    if (!strcmp(s, "NZ")) return 5;
    for (int i = 0; i < 16; i++) if (!strcmp(s, names[i])) return i;
    return -1;
}

/* LI rd, v: a sign-extended imm32 (C7), a zero-extended imm32 (B8),
 * or MOVABS, decided by v alone so pass 1 knows the size */
static void li(int rd, char *s)
{
    struct cval v, t;
    x_cnum(s, &v);
    if (x_bits32) {                     /* no REX in 32-bit code: B8 and an imm32 */
        cv_wrap(&t, &v, 32, 1);
        if (cv_cmp(&t, &v, 1) != 0) { cv_wrap(&t, &v, 32, 0); if (cv_cmp(&t, &v, 0) != 0) die("constant does not fit 32 bits", s); }
        B(184 + rd % 8);
        for (int i = 0; i < 4; i++) B(cv_field(&v, 8 * i, 8));
        return;
    }
    cv_wrap(&t, &v, 32, 0);
    if (cv_cmp(&t, &v, 0) == 0) {
        rex(1, 0, rd, 0);
        B(199);
        modrm(3, 0, rd);
        for (int i = 0; i < 4; i++) B(cv_field(&v, 8 * i, 8));
        return;
    }
    cv_wrap(&t, &v, 32, 1);
    if (cv_cmp(&t, &v, 1) == 0) {
        rex(0, 0, rd, 0);
        B(184 + rd % 8);
        for (int i = 0; i < 4; i++) B(cv_field(&v, 8 * i, 8));
        return;
    }
    rex(1, 0, rd, 0);
    B(184 + rd % 8);
    for (int i = 0; i < 8; i++) B(cv_field(&v, 8 * i, 8));
}

/* an SSE scalar instruction: [prefix] REX 0F opc, modrm(3, reg, rm) */
static void sse(long prefix, int w, long opc, int reg, int rm)
{
    if (prefix) B(prefix);
    rex(w, reg, rm, 0);
    B(15);
    B(opc);
    modrm(3, reg, rm);
}

/* a packed SSE instruction, OP xmm, xmm/mem[, imm8]: [prefix] REX
 * 0F [esc] opc /r [ib]; esc 0 the plain 0F map, 56 the 0F38 map and
 * 58 the 0F3A one (which always carries the imm8). The AES, PCLMUL,
 * SHA and SSSE3 instructions and the SSE2 vector work the crypto
 * assembly needs live in these three maps. */
static void xmm_rm(long prefix, long esc, long opc, char *dst, char *src, long ib, char *mn)
{
    int d = is_xmm(dst), s, r2, ismem;
    long off;
    if (d < 0) die("expected an xmm destination", mn);
    ismem = is_mem(src, &r2, &off);
    s = ismem ? r2 : is_xmm(src);
    if (!ismem && s < 0) die("expected an xmm register or memory", src);
    if (prefix) B(prefix);
    rex(0, d, s, 0);
    B(15);
    if (esc) B(esc);
    B(opc);
    if (ismem) mem(d, r2, off); else modrm(3, d, s);
    if (esc == 58) B(ib);
}

/* a packed shift by a count in the instruction: 66 0F 72/73 /n ib */
static void xmm_shift(long opc, int sub, char *dst, char *cnt, char *mn)
{
    int d = is_xmm(dst);
    if (d < 0) die("expected an xmm register", mn);
    B(102);
    rex(0, 0, d, 0);
    B(15);
    B(opc);
    modrm(3, sub, d);
    B(imm(cnt, 0, 255));
}

static int sse_instr(char *mn, char **a, int n)
{
    int d;                                  /* double (not float) */
    long opc;
    if (!strcmp(mn, "ADDSD") || !strcmp(mn, "ADDSS") || !strcmp(mn, "SUBSD") || !strcmp(mn, "SUBSS") ||
        !strcmp(mn, "MULSD") || !strcmp(mn, "MULSS") || !strcmp(mn, "DIVSD") || !strcmp(mn, "DIVSS")) {
        need(n, 2, mn);
        d = mn[4] == 'D';
        opc = mn[0] == 'A' ? 88 : mn[0] == 'S' ? 92 : mn[0] == 'M' ? 89 : 94;
        sse(d ? 242 : 243, 0, opc, is_xmm(a[0]), is_xmm(a[1]));
        if (is_xmm(a[0]) < 0 || is_xmm(a[1]) < 0) die("expected xmm registers", mn);
        return 1;
    }
    if (!strcmp(mn, "SQRTSD") || !strcmp(mn, "SQRTSS")) {
        need(n, 2, mn);
        sse(mn[5] == 'D' ? 242 : 243, 0, 81, is_xmm(a[0]), is_xmm(a[1]));
        return 1;
    }
    if (!strcmp(mn, "UCOMISD") || !strcmp(mn, "UCOMISS")) {
        need(n, 2, mn);
        sse(mn[6] == 'D' ? 102 : 0, 0, 46, is_xmm(a[0]), is_xmm(a[1]));
        return 1;
    }
    if (!strcmp(mn, "CVTSI2SD") || !strcmp(mn, "CVTSI2SS")) {
        need(n, 2, mn);
        sse(mn[7] == 'D' ? 242 : 243, 1, 42, is_xmm(a[0]), x_reg(a[1]));
        return 1;
    }
    if (!strcmp(mn, "CVTTSD2SI") || !strcmp(mn, "CVTTSS2SI")) {
        need(n, 2, mn);
        sse(mn[5] == 'D' ? 242 : 243, 1, 44, x_reg(a[0]), is_xmm(a[1]));
        return 1;
    }
    if (!strcmp(mn, "CVTSS2SD")) { need(n, 2, mn); sse(243, 0, 90, is_xmm(a[0]), is_xmm(a[1])); return 1; }
    if (!strcmp(mn, "CVTSD2SS")) { need(n, 2, mn); sse(242, 0, 90, is_xmm(a[0]), is_xmm(a[1])); return 1; }
    if (!strcmp(mn, "XORPD") || !strcmp(mn, "XORPS")) {
        need(n, 2, mn);
        sse(mn[4] == 'D' ? 102 : 0, 0, 87, is_xmm(a[0]), is_xmm(a[1]));
        return 1;
    }
    if (!strcmp(mn, "MOVSD") || !strcmp(mn, "MOVSS")) {
        need(n, 2, mn);
        sse(mn[4] == 'D' ? 242 : 243, 0, 16, is_xmm(a[0]), is_xmm(a[1]));
        return 1;
    }
    /* the packed moves: MOVDQA needs 16-aligned memory, MOVDQU does
     * not; the store form is mem, xmm, a register move the load form */
    if (!strcmp(mn, "MOVDQA") || !strcmp(mn, "MOVDQU")) {
        int r2;
        long off, prefix = mn[5] == 'A' ? 102 : 243;
        need(n, 2, mn);
        if (is_xmm(a[0]) >= 0) xmm_rm(prefix, 0, 111, a[0], a[1], 0, mn);
        else if (is_mem(a[0], &r2, &off) && is_xmm(a[1]) >= 0) {
            B(prefix);
            rex(0, is_xmm(a[1]), r2, 0);
            B(15); B(127); mem(is_xmm(a[1]), r2, off);
        } else die("bad packed move operands", mn);
        return 1;
    }
    /* two-operand packed integer work (66 0F opc) */
    {
        long opc = !strcmp(mn, "PXOR") ? 239 : !strcmp(mn, "PAND") ? 219 :
                   !strcmp(mn, "PANDN") ? 223 : !strcmp(mn, "POR") ? 235 :
                   !strcmp(mn, "PADDB") ? 252 : !strcmp(mn, "PADDW") ? 253 :
                   !strcmp(mn, "PADDD") ? 254 : !strcmp(mn, "PADDQ") ? 212 :
                   !strcmp(mn, "PSUBD") ? 250 : !strcmp(mn, "PSUBQ") ? 251 :
                   !strcmp(mn, "PUNPCKLDQ") ? 98 : !strcmp(mn, "PUNPCKHDQ") ? 106 :
                   !strcmp(mn, "PUNPCKLQDQ") ? 108 : !strcmp(mn, "PUNPCKHQDQ") ? 109 : 0;
        if (opc) { need(n, 2, mn); xmm_rm(102, 0, opc, a[0], a[1], 0, mn); return 1; }
    }
    /* the 0F38 map (66: the AES rounds, PCLMUL's stablemate PSHUFB;
     * no prefix: SHA-NI) and the 0F3A map with its imm8 */
    {
        long opc = !strcmp(mn, "AESENC") ? 220 : !strcmp(mn, "AESENCLAST") ? 221 :
                   !strcmp(mn, "AESDEC") ? 222 : !strcmp(mn, "AESDECLAST") ? 223 :
                   !strcmp(mn, "AESIMC") ? 219 : !strcmp(mn, "PSHUFB") ? 0 : -1;
        if (opc >= 0) { need(n, 2, mn); xmm_rm(102, 56, opc, a[0], a[1], 0, mn); return 1; }
        opc = !strcmp(mn, "SHA256RNDS2") ? 203 : !strcmp(mn, "SHA256MSG1") ? 204 :
              !strcmp(mn, "SHA256MSG2") ? 205 : -1;
        if (opc >= 0) { need(n, 2, mn); xmm_rm(0, 56, opc, a[0], a[1], 0, mn); return 1; }
        opc = !strcmp(mn, "PCLMULQDQ") ? 68 : !strcmp(mn, "AESKEYGENASSIST") ? 223 :
              !strcmp(mn, "PALIGNR") ? 15 : -1;
        if (opc >= 0) { need(n, 3, mn); xmm_rm(102, 58, opc, a[0], a[1], imm(a[2], 0, 255), mn); return 1; }
    }
    /* PSHUFD is in the plain 0F map but carries an imm8 like 0F3A's */
    if (!strcmp(mn, "PSHUFD")) { need(n, 3, mn); xmm_rm(102, 0, 112, a[0], a[1], 0, mn); B(imm(a[2], 0, 255)); return 1; }
    if (!strcmp(mn, "MOVHLPS")) {
        need(n, 2, mn);
        if (is_xmm(a[0]) < 0 || is_xmm(a[1]) < 0) die("expected xmm registers", mn);
        sse(0, 0, 18, is_xmm(a[0]), is_xmm(a[1]));
        return 1;
    }
    /* the packed shifts by a count in the instruction */
    {
        long opc = 115;
        int sub = !strcmp(mn, "PSLLDQ") ? 7 : !strcmp(mn, "PSRLDQ") ? 3 :
                  !strcmp(mn, "PSLLQ") ? 6 : !strcmp(mn, "PSRLQ") ? 2 : -1;
        if (sub < 0) { opc = 114; sub = !strcmp(mn, "PSLLD") ? 6 : !strcmp(mn, "PSRLD") ? 2 : -1; }
        if (sub >= 0) { need(n, 2, mn); xmm_shift(opc, sub, a[0], a[1], mn); return 1; }
    }
    return 0;
}

/* the ALU group: the opcode's reg-field number (/n) by base name */
static int alu_n(char *base)
{
    if (!strcmp(base, "ADD")) return 0;
    if (!strcmp(base, "OR")) return 1;
    if (!strcmp(base, "ADC")) return 2;
    if (!strcmp(base, "SBB")) return 3;
    if (!strcmp(base, "AND")) return 4;
    if (!strcmp(base, "SUB")) return 5;
    if (!strcmp(base, "XOR")) return 6;
    if (!strcmp(base, "CMP")) return 7;
    return -1;
}

void x_instr(char *mn, char *rest)
{
    char *a[8], up[24], base[24];
    int n = split(rest, a, 8), i, r, r2, ismem, w = 1;
    long off, add, v;
    struct sym *y;
    for (i = 0; mn[i] && i < 23; i++) up[i] = (char)toupper(mn[i]);
    up[i] = 0;
    if (cursec != 0) die("instruction outside .text", mn);
    if (sse_instr(up, a, n)) return;

    /* no operands */
    if (!strcmp(up, "NOP")) { need(n, 0, mn); B(144); return; }
    if (!strcmp(up, "RET")) { need(n, 0, mn); B(195); return; }
    if (!strcmp(up, "HLT")) { need(n, 0, mn); B(244); return; }
    if (!strcmp(up, "CLI")) { need(n, 0, mn); B(250); return; }
    if (!strcmp(up, "STI")) { need(n, 0, mn); B(251); return; }
    if (!strcmp(up, "CLD")) { need(n, 0, mn); B(252); return; }
    if (!strcmp(up, "STD")) { need(n, 0, mn); B(253); return; }
    /* the string moves and fills, rcx times (REP): rdi the destination,
     * rsi the source, al or rax the value; the direction flag says
     * which way (CLD up) */
    if (!strcmp(up, "REPMOVSB")) { need(n, 0, mn); B(243); B(164); return; }
    if (!strcmp(up, "REPMOVSQ")) { need(n, 0, mn); B(243); B(72); B(165); return; }
    if (!strcmp(up, "REPSTOSB")) { need(n, 0, mn); B(243); B(170); return; }
    if (!strcmp(up, "REPSTOSQ")) { need(n, 0, mn); B(243); B(72); B(171); return; }
    if (!strcmp(up, "PUSHF")) { need(n, 0, mn); B(156); return; }
    if (!strcmp(up, "POPF")) { need(n, 0, mn); B(157); return; }
    if (!strcmp(up, "INT3")) { need(n, 0, mn); B(204); return; }
    if (!strcmp(up, "INT")) { need(n, 1, mn); B(205); B(imm(a[0], 0, 255)); return; }
    if (!strcmp(up, "SYSCALL")) { need(n, 0, mn); B(15); B(5); return; }
    if (!strcmp(up, "SYSRET")) { need(n, 0, mn); rex(1, 0, 0, 0); B(15); B(7); return; }
    if (!strcmp(up, "IRETQ")) { need(n, 0, mn); rex(1, 0, 0, 0); B(207); return; }
    if (!strcmp(up, "CQO")) { need(n, 0, mn); rex(1, 0, 0, 0); B(153); return; }
    if (!strcmp(up, "RETFQ")) { need(n, 0, mn); rex(1, 0, 0, 0); B(203); return; }
    if (!strcmp(up, "RDMSR")) { need(n, 0, mn); B(15); B(50); return; }
    if (!strcmp(up, "WRMSR")) { need(n, 0, mn); B(15); B(48); return; }
    if (!strcmp(up, "CPUID")) { need(n, 0, mn); B(15); B(162); return; }
    if (!strcmp(up, "RDTSC")) { need(n, 0, mn); B(15); B(49); return; }
    if (!strcmp(up, "INB")) { need(n, 0, mn); B(236); return; }          /* al, dx */
    if (!strcmp(up, "OUTB")) { need(n, 0, mn); B(238); return; }         /* dx, al */
    if (!strcmp(up, "INW")) { need(n, 0, mn); B(102); B(237); return; }
    if (!strcmp(up, "OUTW")) { need(n, 0, mn); B(102); B(239); return; }
    if (!strcmp(up, "INL")) { need(n, 0, mn); B(237); return; }
    if (!strcmp(up, "OUTL")) { need(n, 0, mn); B(239); return; }
    if (!strcmp(up, "RDRAND")) { need(n, 1, mn); r = x_reg(a[0]); rex(1, 0, r, 0); B(15); B(199); modrm(3, 6, r); return; }
    if (!strcmp(up, "LGDT") || !strcmp(up, "LIDT")) {
        need(n, 1, mn);
        if (!is_mem(a[0], &r2, &off)) die("expected a memory operand", a[0]);
        rex(0, 0, r2, 0); B(15); B(1); mem(up[1] == 'G' ? 2 : 3, r2, off);
        return;
    }
    if (!strcmp(up, "LTR")) { need(n, 1, mn); r = x_reg(a[0]); rex(0, 0, r, 0); B(15); B(0); modrm(3, 3, r); return; }
    if (!strcmp(up, "INVLPG")) {
        need(n, 1, mn);
        if (!is_mem(a[0], &r2, &off)) die("expected a memory operand", a[0]);
        rex(0, 0, r2, 0); B(15); B(1); mem(7, r2, off);
        return;
    }
    if (!strcmp(up, "STMXCSR") || !strcmp(up, "LDMXCSR")) {
        need(n, 1, mn);
        if (!is_mem(a[0], &r2, &off)) die("expected a memory operand", a[0]);
        rex(0, 0, r2, 0); B(15); B(174); mem(up[0] == 'S' ? 3 : 2, r2, off);
        return;
    }
    if (!strcmp(up, "MOVUPS") || !strcmp(up, "MOVAPS")) {
        /* no prefix: load 0F 10 (UPS) or 0F 28 (APS), store +1; the
         * register move is the load form. (What stood here before
         * wrote 66 0F 10 for MOVAPS: that is MOVAPD.) */
        long opc = up[3] == 'A' ? 40 : 16;
        need(n, 2, mn);
        if (is_xmm(a[0]) >= 0 && is_xmm(a[1]) >= 0) {
            rex(0, is_xmm(a[0]), is_xmm(a[1]), 0); B(15); B(opc); modrm(3, is_xmm(a[0]), is_xmm(a[1]));
            return;
        }
        if (is_xmm(a[0]) >= 0 && is_mem(a[1], &r2, &off)) {
            rex(0, is_xmm(a[0]), r2, 0); B(15); B(opc); mem(is_xmm(a[0]), r2, off);
            return;
        }
        if (is_mem(a[0], &r2, &off) && is_xmm(a[1]) >= 0) {
            rex(0, is_xmm(a[1]), r2, 0); B(15); B(opc + 1); mem(is_xmm(a[1]), r2, off);
            return;
        }
        die("bad MOVUPS operands", rest);
    }
    /* BSWAP reverses a register's bytes (0F C8+r); BSWAPQ is the
     * 64-bit form, the bare name the 32-bit one (zero-extended) */
    if (!strcmp(up, "BSWAP") || !strcmp(up, "BSWAPQ") || !strcmp(up, "BSWAPL")) {
        need(n, 1, mn);
        r = x_reg(a[0]);
        rex(up[5] == 'Q', 0, r, 0);
        B(15); B(200 + r % 8);
        return;
    }
    /* CMOVcc rd, rs/mem (0F 40+cc), the width from a Q or L suffix as
     * elsewhere: CMOVAEQ, CMOVLL; without one, 64-bit */
    if (!strncmp(up, "CMOV", 4)) {
        char ccb[8];
        int m = (int)strlen(up), w8 = 1, c;
        strcpy(ccb, up + 4);
        if (m > 5 && (ccb[m - 5] == 'Q' || ccb[m - 5] == 'L')) {
            w8 = ccb[m - 5] == 'Q';
            ccb[m - 5] = 0;
            if (cc(ccb) < 0) strcpy(ccb, up + 4);   /* that L was CMOVL's own */
        }
        if ((c = cc(ccb)) >= 0) {
            need(n, 2, mn);
            r = x_reg(a[0]);
            ismem = is_mem(a[1], &r2, &off);
            rex(w8, r, ismem ? r2 : x_reg(a[1]), 0);
            B(15); B(64 + c);
            if (ismem) mem(r, r2, off); else modrm(3, r, x_reg(a[1]));
            return;
        }
    }
    if (!strcmp(up, "JMPF")) {
        /* a far jump in .bits32 code (the boot stub into the 64-bit
         * code segment, an AP trampoline likewise): EA off32, selector;
         * the off32 is an ABS32 field (the writer subtracts the
         * kernel's virtual offset in the addend) */
        if (!x_bits32) die("JMPF is for .bits32 code", mn);
        if (n < 1 || n > 2) die("wrong operand count", mn);
        y = target(a[0], &add);
        long sel = n == 2 ? imm(a[1], 0, 65535) : 8;
        B(234); add_rel(X_ABS32, y, add); i32(0); B(sel); B(sel / 256);
        return;
    }

    if (!strcmp(up, "PUSH")) {
        need(n, 1, mn);
        if ((r = is_reg(a[0])) >= 0) { rex(0, 0, r, 0); B(80 + r % 8); return; }
        if (is_mem(a[0], &r2, &off)) { rex(0, 0, r2, 0); B(255); mem(6, r2, off); return; }
        B(104); i32(imm(a[0], -2147483648L, 2147483647L)); return;
    }
    if (!strcmp(up, "POP")) { need(n, 1, mn); r = x_reg(a[0]); rex(0, 0, r, 0); B(88 + r % 8); return; }

    if (!strcmp(up, "JMP")) {
        need(n, 1, mn);
        if ((r = is_reg(a[0])) >= 0) { rex(0, 0, r, 0); B(255); modrm(3, 4, r); return; }
        y = target(a[0], &add); B(233); pcrel(y, add); return;
    }
    if (!strcmp(up, "CALL")) {
        need(n, 1, mn);
        if ((r = is_reg(a[0])) >= 0) { rex(0, 0, r, 0); B(255); modrm(3, 2, r); return; }
        y = target(a[0], &add); B(232); pcrel(y, add); return;
    }
    if (up[0] == 'J' && cc(up + 1) >= 0) {
        need(n, 1, mn);
        y = target(a[0], &add);
        B(15); B(128 + cc(up + 1)); pcrel(y, add);
        return;
    }
    if (!strncmp(up, "SET", 3) && cc(up + 3) >= 0) {
        need(n, 1, mn);
        r = x_reg(a[0]);                     /* the register's low byte */
        rex(0, 0, r, r >= 4 && r < 8);
        B(15); B(144 + cc(up + 3)); modrm(3, 0, r);
        return;
    }

    if (!strcmp(up, "LI")) {
        need(n, 2, mn);
        char *q = skipws(a[1]);
        if (isalpha(*q) || *q == '_' || *q == '.') {
            struct sym *yy;
            long ad = expr(q, &yy);
            if (yy) {
                if (!x_bits32) die("LI of a symbol is for .bits32 code (LA in 64-bit code)", a[1]);
                if (pass == 2 && yy->sec < 0 && !yy->ext) die("undefined symbol", yy->name);
                r = x_reg(a[0]);
                B(184 + r % 8); add_rel(X_ABS32, yy, ad); i32(0);
                return;
            }
        }
        li(x_reg(a[0]), a[1]);
        return;
    }
    if (!strcmp(up, "LA")) {
        need(n, 2, mn);
        r = x_reg(a[0]);
        y = target(a[1], &add);
        rex(1, r, 0, 0); B(141); modrm(0, r, 5); pcrel(y, add);
        return;
    }
    if (!strcmp(up, "LEA")) {
        need(n, 2, mn);
        r = x_reg(a[0]);
        if (!is_mem(a[1], &r2, &off)) die("LEA needs a memory operand (LA for a symbol)", a[1]);
        rex(1, r, r2, 0); B(141); mem(r, r2, off);
        return;
    }

    /* the extending loads, and MOVSLQ: rd, mem or reg */
    {
        long opc = !strcmp(up, "MOVZBQ") ? 182 : !strcmp(up, "MOVSBQ") ? 190 :
                   !strcmp(up, "MOVZWQ") ? 183 : !strcmp(up, "MOVSWQ") ? 191 : 0;
        if (opc || !strcmp(up, "MOVSLQ")) {
            need(n, 2, mn);
            r = x_reg(a[0]);
            ismem = is_mem(a[1], &r2, &off);
            rex(1, r, ismem ? r2 : x_reg(a[1]), 0);
            if (opc) { B(15); B(opc); } else B(99);
            if (ismem) mem(r, r2, off); else modrm(3, r, x_reg(a[1]));
            return;
        }
    }

    /* MOVD/MOVQ between a general register and an xmm register */
    if ((!strcmp(up, "MOVD") || !strcmp(up, "MOVQ")) && n == 2 &&
        (is_xmm(a[0]) >= 0 || is_xmm(a[1]) >= 0)) {
        w = up[3] == 'Q';
        if (is_xmm(a[0]) >= 0) sse(102, w, 110, is_xmm(a[0]), x_reg(a[1]));
        else sse(102, w, 126, is_xmm(a[1]), x_reg(a[0]));
        return;
    }

    /* MOV to and from control and segment registers */
    if ((!strcmp(up, "MOVQ") || !strcmp(up, "MOVL") || !strcmp(up, "MOVW")) && n == 2 &&
        (is_cr(a[0]) >= 0 || is_cr(a[1]) >= 0 || is_seg(a[0]) >= 0)) {
        if (is_seg(a[0]) >= 0) {
            r = x_reg(a[1]);
            rex(0, 0, r, 0); B(142); modrm(3, is_seg(a[0]), r);
            return;
        }
        if (is_cr(a[0]) >= 0) {
            r = x_reg(a[1]);
            rex(x_bits32 ? 0 : 1, is_cr(a[0]), r, 0); B(15); B(34); modrm(3, is_cr(a[0]), r);
            return;
        }
        r = x_reg(a[0]);
        rex(x_bits32 ? 0 : 1, is_cr(a[1]), r, 0); B(15); B(32); modrm(3, is_cr(a[1]), r);
        return;
    }

    /* MOVB/MOVW/MOVL/MOVQ: reg,reg; reg,mem; mem,reg; reg,imm */
    if (!strcmp(up, "MOVQ") || !strcmp(up, "MOVL") || !strcmp(up, "MOVW") || !strcmp(up, "MOVB")) {
        need(n, 2, mn);
        int size = up[3] == 'Q' ? 8 : up[3] == 'L' ? 4 : up[3] == 'W' ? 2 : 1;
        if (is_mem(a[0], &r2, &off)) {                 /* a store */
            r = x_reg(a[1]);
            if (size == 2) B(102);
            rex(size == 8, r, r2, size == 1 && r >= 4 && r < 8);
            B(size == 1 ? 136 : 137);
            mem(r, r2, off);
            return;
        }
        r = x_reg(a[0]);
        if (is_mem(a[1], &r2, &off)) {
            if (size == 2) B(102);
            op_rm(size == 8, size == 1 ? 138 : 139, r, 0, r2, off, 1);
            return;
        }
        if ((r2 = is_reg(a[1])) >= 0) {
            if (size == 2) B(102);
            rex(size == 8, r2, r, size == 1 && (r2 >= 4 && r2 < 8));
            B(size == 1 ? 136 : 137);
            modrm(3, r2, r);
            return;
        }
        if (is_imm(a[1], &v)) {                        /* like LI, at this size */
            if (size == 8) { li(r, a[1]); return; }
            if (size == 2) B(102);
            rex(0, 0, r, size == 1 && r >= 4 && r < 8);
            B((size == 1 ? 176 : 184) + r % 8);
            if (size == 4) i32(v); else if (size == 2) { B(v); B(x_fdiv(v, 256)); } else B(v);
            return;
        }
        die("bad MOV operands", rest);
    }

    /* a Q or L suffix picks the width of what follows */
    strcpy(base, up);
    i = (int)strlen(base);
    if (i > 1 && (base[i - 1] == 'Q' || base[i - 1] == 'L')) { w = base[i - 1] == 'Q'; base[i - 1] = 0; }

    /* the ALU group: OP rd, rs|mem|imm and OP mem, rs|imm */
    {
        int anum = alu_n(base);
        if (anum >= 0) {
            need(n, 2, mn);
            long opc = anum * 8 + 1;   /* ADD 01, OR 09, ADC 17, SBB 25,
                                        * AND 33, SUB 41, XOR 49, CMP 57 */
            if (is_mem(a[0], &r2, &off)) {
                if ((r = is_reg(a[1])) >= 0) { rex(w, r, r2, 0); B(opc); mem(r, r2, off); return; }
                v = imm(a[1], -2147483648L, 2147483647L);
                rex(w, 0, r2, 0);
                if (x_fits(v, -128, 127)) { B(131); mem(anum, r2, off); B(v); }
                else { B(129); mem(anum, r2, off); i32(v); }
                return;
            }
            r = x_reg(a[0]);
            if ((r2 = is_reg(a[1])) >= 0) { rex(w, r2, r, 0); B(opc); modrm(3, r2, r); return; }
            if (is_mem(a[1], &r2, &off)) { op_rm(w, opc + 2, r, 0, r2, off, 1); return; }
            v = imm(a[1], -2147483648L, 2147483647L);
            rex(w, 0, r, 0);
            if (x_fits(v, -128, 127)) { B(131); modrm(3, anum, r); B(v); }
            else { B(129); modrm(3, anum, r); i32(v); }
            return;
        }
    }

    if (!strcmp(base, "IMUL") && n == 1) {
        /* the one-operand form: rdx:rax = rax * rm (F7 /5), like MUL */
        if (is_mem(a[0], &r2, &off)) { rex(w, 0, r2, 0); B(247); mem(5, r2, off); return; }
        r = x_reg(a[0]);
        rex(w, 0, r, 0); B(247); modrm(3, 5, r);
        return;
    }
    if (!strcmp(base, "IMUL")) {
        need(n, 2, mn);
        r = x_reg(a[0]);
        if ((r2 = is_reg(a[1])) >= 0) { rex(w, r, r2, 0); B(15); B(175); modrm(3, r, r2); return; }
        if (is_mem(a[1], &r2, &off)) { rex(w, r, r2, 0); B(15); B(175); mem(r, r2, off); return; }
        v = imm(a[1], -2147483648L, 2147483647L);
        rex(w, r, r, 0);
        if (x_fits(v, -128, 127)) { B(107); modrm(3, r, r); B(v); }
        else { B(105); modrm(3, r, r); i32(v); }
        return;
    }
    if (!strcmp(base, "TEST")) {
        need(n, 2, mn);
        r = x_reg(a[0]);
        if ((r2 = is_reg(a[1])) >= 0) { rex(w, r2, r, 0); B(133); modrm(3, r2, r); return; }
        v = imm(a[1], -2147483648L, 2147483647L);
        rex(w, 0, r, 0); B(247); modrm(3, 0, r); i32(v);
        return;
    }
    if (!strcmp(base, "SHL") || !strcmp(base, "SHR") || !strcmp(base, "SAR") ||
        !strcmp(base, "ROL") || !strcmp(base, "ROR") || !strcmp(base, "RCL") || !strcmp(base, "RCR")) {
        need(n, 2, mn);
        int sn = !strcmp(base, "ROL") ? 0 : !strcmp(base, "ROR") ? 1 :
                 !strcmp(base, "RCL") ? 2 : !strcmp(base, "RCR") ? 3 :
                 !strcmp(base, "SHL") ? 4 : !strcmp(base, "SHR") ? 5 : 7;
        r = x_reg(a[0]);
        char b[16];
        lowcase(b, skipws(a[1]), sizeof b);
        rex(w, 0, r, 0);
        if (!strcmp(b, "cl")) { B(211); modrm(3, sn, r); return; }
        v = imm(a[1], 0, 63);
        if (v == 1) { B(209); modrm(3, sn, r); return; }   /* by-one form */
        B(193); modrm(3, sn, r); B(v);
        return;
    }
    if (!strcmp(base, "NEG") || !strcmp(base, "NOT") || !strcmp(base, "INC") || !strcmp(base, "DEC")) {
        need(n, 1, mn);
        int un = !strcmp(base, "NEG") ? 3 : !strcmp(base, "NOT") ? 2 : !strcmp(base, "INC") ? 0 : 1;
        long opc = un >= 2 ? 247 : 255;
        if (is_mem(a[0], &r2, &off)) { rex(w, 0, r2, 0); B(opc); mem(un, r2, off); return; }
        r = x_reg(a[0]);
        rex(w, 0, r, 0); B(opc); modrm(3, un, r);
        return;
    }
    if (!strcmp(base, "DIV") || !strcmp(base, "IDIV") || !strcmp(base, "MUL")) {
        need(n, 1, mn);
        int dn = !strcmp(base, "DIV") ? 6 : !strcmp(base, "IDIV") ? 7 : 4;
        if (is_mem(a[0], &r2, &off)) { rex(w, 0, r2, 0); B(247); mem(dn, r2, off); return; }
        r = x_reg(a[0]);
        rex(w, 0, r, 0); B(247); modrm(3, dn, r);
        return;
    }
    if (!strcmp(base, "XCHG")) {
        need(n, 2, mn);
        if (is_mem(a[0], &r2, &off)) { r = x_reg(a[1]); rex(w, r, r2, 0); B(135); mem(r, r2, off); return; }
        r = x_reg(a[0]);
        if (is_mem(a[1], &r2, &off)) { rex(w, r, r2, 0); B(135); mem(r, r2, off); return; }
        r2 = x_reg(a[1]);
        rex(w, r, r2, 0); B(135); modrm(3, r, r2);
        return;
    }
    if (!strcmp(base, "CMPXCHG") || !strcmp(base, "LCMPXCHG")) {
        need(n, 2, mn);
        if (!is_mem(a[0], &r2, &off)) die("CMPXCHG needs a memory first operand", a[0]);
        r = x_reg(a[1]);
        if (base[0] == 'L') B(240);                    /* LOCK */
        rex(w, r, r2, 0); B(15); B(177); mem(r, r2, off);
        return;
    }
    die("unknown instruction", mn);
}
