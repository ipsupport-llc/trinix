/* cpu.c - trivm ISA v2 interpreter: decode cache, MMU, exceptions.
 * The contract is docs/ISA.md; keep the two in step. */
#include "vm.h"
#include "fpu.h"
#include "../disk.h"
#include <stdlib.h>
#include <string.h>

/* The machine has nharts harts. Hart 0 starts at the reset vector;
 * the others wait until the kernel writes HART_START, then each runs
 * on a host thread of its own. */
static void enc9_init(void);

Mach *mach_new(int64_t mem_trytes, int nharts)
{
    tri_init();
    enc9_init();
    Mach *m = calloc(1, sizeof(Mach));
    m->memsz = mem_trytes / 3 * 3;
    m->mem = calloc((size_t)m->memsz, sizeof(int16_t));
    m->dc = calloc((size_t)(m->memsz / 3), sizeof(uint64_t));
    if (nharts < 1) nharts = 1;
    if (nharts > MAXHARTS) nharts = MAXHARTS;
    m->nharts = nharts;
    pthread_mutex_init(&m->dev, NULL);
    pthread_mutex_init(&m->amo, NULL);
    for (int h = 0; h < nharts; h++) {
        VM *vm = calloc(1, sizeof(VM));
        vm->m = m;
        vm->mem = m->mem;
        vm->memsz = m->memsz;
        vm->dc = m->dc;
        vm->hartid = h;
        vm->running = h == 0;
        vm->fva = vm->rva = vm->wva = -1;   /* no page cached */
        host_pair(vm->wake);          /* -1, -1 if it fails: WFI then wakes by time only */
        m->hart[h] = vm;
    }
    return m;
}

void mach_free(Mach *m)
{
    disk_close(m->blk);                /* flushed: the guest halted or reboots */
    for (int h = 0; h < m->nharts; h++) {
        host_pair_close(m->hart[h]->wake);
        free(m->hart[h]);
    }
    free(m->mem);
    free(m->dc);
    pthread_mutex_destroy(&m->dev);
    pthread_mutex_destroy(&m->amo);
    free(m);
}

void hart_wake(VM *vm)
{
    host_ping(vm->wake[1]);
}

/* stop every hart; the first code given is the machine's exit code */
void mach_stop(Mach *m, int code)
{
    int none = -1000000;
    __atomic_compare_exchange_n(&m->exitcode, &none, code, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    for (int h = 0; h < m->nharts; h++) {
        __atomic_store_n(&m->hart[h]->running, 0, __ATOMIC_SEQ_CST);
        hart_wake(m->hart[h]);
    }
}

static void *hart_thread(void *arg)
{
    vm_run((VM *)arg);
    return NULL;
}

/* HART_START: hart h begins in S mode at pc, IRQs off */
void hart_start(Mach *m, int h, int64_t pc)
{
    if (h <= 0 || h >= m->nharts || m->threaded[h]) return;
    VM *vm = m->hart[h];
    vm->pc = pc;
    vm->umode = 0;
    vm->ie = 0;
    __atomic_store_n(&vm->running, 1, __ATOMIC_SEQ_CST);
    if (pthread_create(&m->thread[h], NULL, hart_thread, vm) == 0) m->threaded[h] = 1;
}

/* hart 0 runs on the caller's thread; when it stops, so do the others */
int mach_run(Mach *m)
{
    m->exitcode = -1000000;
    vm_run(m->hart[0]);
    if (m->exitcode == -1000000) m->exitcode = m->hart[0]->exitcode;
    mach_stop(m, m->exitcode);
    for (int h = 1; h < m->nharts; h++)
        if (m->threaded[h]) { pthread_join(m->thread[h], NULL); m->threaded[h] = 0; }
    return m->exitcode;
}

void mem_ww(VM *vm, int64_t a, int64_t v)
{
    int64_t t0 = wrap9(v), r = (v - t0) / P9;
    int64_t t1 = wrap9(r);
    r = (r - t1) / P9;
    vm->mem[a] = (int16_t)t0;
    vm->mem[a + 1] = (int16_t)t1;
    vm->mem[a + 2] = (int16_t)wrap9(r);
    __atomic_store_n(&vm->dc[a / 3], 0, __ATOMIC_RELAXED);
}

int64_t bct_to_val(bct w) { return tri_decode(w); }
bct     val_to_bct(int64_t v) { return tri_encode(v); }

void tlb_flush(VM *vm)
{
    memset(vm->tlb_tag, 0, sizeof vm->tlb_tag);
    vm->fva = vm->rva = vm->wva = -1;
}

/* ---- balanced digit helpers (slow path: decode, tritwise ops) ---- */

static void digits(int64_t v, int8_t *t)
{
    for (int i = 0; i < 27; i++) {
        int64_t r = ((v % 3) + 3) % 3;
        if (r == 2) r = -1;
        t[i] = (int8_t)r;
        v = (v - r) / 3;
    }
}

static int64_t undigits(const int8_t *t, int pos, int n)
{
    int64_t x = 0;
    for (int i = n - 1; i >= 0; i--) x = x * 3 + t[pos + i];
    return x;
}

/* powers of three and the balanced residue: shifts and trit fields are
 * plain arithmetic on the value, no digit-by-digit decoding */
static const int64_t P3[28] = {
    1LL, 3LL, 9LL, 27LL, 81LL, 243LL, 729LL, 2187LL, 6561LL, 19683LL, 59049LL,
    177147LL, 531441LL, 1594323LL, 4782969LL, 14348907LL, 43046721LL,
    129140163LL, 387420489LL, 1162261467LL, 3486784401LL, 10460353203LL,
    31381059609LL, 94143178827LL, 282429536481LL, 847288609443LL,
    2541865828329LL, 7625597484987LL };

static inline int64_t bmod(int64_t v, int64_t m)     /* in ±(m-1)/2 */
{
    int64_t r = v % m, h = (m - 1) / 2;
    if (r > h) r -= m;
    else if (r < -h) r += m;
    return r;
}

static int64_t tshift(int64_t v, int64_t n)
{
    if (n >= 27 || n <= -27) return 0;
    if (n > 0) return bmod(v, P3[27 - n]) * P3[n];
    if (n < 0) return (v - bmod(v, P3[-n])) / P3[-n];
    return v;
}

/* Tritwise operations on the BCT form (tri.h): a word becomes two
 * 27-bit masks, the trits that are +1 and the trits that are -1, so
 * min, max, product and the trit sum are a few bit operations and a
 * popcount. A tryte's pattern comes from a table. */
static uint32_t enc9[19683];             /* tryte value + 9841 -> 18-bit BCT */

static void enc9_init(void)
{
    for (int v = -9841; v <= 9841; v++) {
        int a = v < 0 ? -v : v;
        uint32_t pat = 0;
        for (int i = 0; i < 9; i++) {
            int d = a % 3;
            a /= 3;
            if (d > 1) { a++; d -= 3; }
            int t = v < 0 ? -d : d;
            pat |= (uint32_t)(t == 0 ? 0 : t > 0 ? 1 : 2) << (2 * i);
        }
        enc9[v + 9841] = pat;
    }
}

static inline uint64_t bct_of(int64_t v)
{
    int64_t t0 = bmod(v, 19683), r = (v - t0) / 19683;
    int64_t t1 = bmod(r, 19683), t2 = (r - t1) / 19683;
    return (uint64_t)enc9[t0 + 9841] | (uint64_t)enc9[t1 + 9841] << 18 |
           (uint64_t)enc9[t2 + 9841] << 36;
}

#define POS(w) ((w) & 0x15555555555555ULL)          /* +1 trits: bit 2i */
#define NEG(w) (((w) >> 1) & 0x15555555555555ULL)   /* -1 trits: bit 2i+1, moved to 2i */

static int64_t tritwise(int64_t x, int64_t y, int op)
{
    uint64_t a = bct_of(x), b = bct_of(y), ap = POS(a), an = NEG(a), bp = POS(b), bn = NEG(b), p, n;
    if (op == OP_TMIN) { p = ap & bp; n = an | bn; }
    else if (op == OP_TMAX) { p = ap | bp; n = an & bn; }
    else { p = (ap & bp) | (an & bn); n = (ap & bn) | (an & bp); }
    return tri_decode(p | n << 1);
}

/* the sum of a word's trits, and the sum of the tritwise product */
static int64_t tsum(int64_t x)
{
    uint64_t a = bct_of(x);
    return __builtin_popcountll(POS(a)) - __builtin_popcountll(NEG(a));
}

static int64_t tdot(int64_t x, int64_t y)
{
    uint64_t a = bct_of(x), b = bct_of(y), ap = POS(a), an = NEG(a), bp = POS(b), bn = NEG(b);
    return __builtin_popcountll((ap & bp) | (an & bn)) - __builtin_popcountll((ap & bn) | (an & bp));
}

static int64_t field_get(int64_t v, int64_t imm)
{
    int pos = (int)(imm % 27), len = (int)(imm / 27);
    if (pos < 0 || len <= 0) return 0;
    if (pos + len > 27) len = 27 - pos;
    if (pos) v = (v - bmod(v, P3[pos])) / P3[pos];
    return len == 27 ? v : bmod(v, P3[len]);
}

static int64_t field_set(int64_t dst, int64_t src, int64_t imm)
{
    int pos = (int)(imm % 27), len = (int)(imm / 27);
    if (pos < 0 || len <= 0) return dst;
    if (pos + len > 27) len = 27 - pos;
    int64_t old = field_get(dst, pos + 27 * (int64_t)len);
    int64_t f = len == 27 ? src : bmod(src, P3[len]);
    return dst + (f - old) * P3[pos];
}

static void decode(Dec *d, int64_t w)
{
    int8_t t[27];
    digits(w, t);
    d->op = (int8_t)undigits(t, F_OP, W_REG);
    d->rd = (int8_t)undigits(t, F_RD, W_REG);
    d->rs1 = (int8_t)undigits(t, F_RS1, W_REG);
    d->rs2 = (int8_t)undigits(t, F_RS2, W_REG);
    d->take[0] = t[F_COND + COND_LT] != 0;
    d->take[1] = t[F_COND + COND_EQ] != 0;
    d->take[2] = t[F_COND + COND_GT] != 0;
    d->link = t[F_COND + COND_LNK] != 0;
    switch (d->op) {
    case OP_TRAP: case OP_LUI: case OP_MOVI: case OP_B:
        d->imm = undigits(t, 0, W_UIMM); break;
    case OP_LDTX: case OP_STTX: case OP_LDWX: case OP_STWX:
        d->imm = undigits(t, 0, W_XIMM); break;
    default:
        d->imm = undigits(t, 0, W_IMM); break;
    }
    /* register fields must name r0..r26; which fields exist depends on
     * the format (U and B reuse the low trits for the immediate) */
    int nreg = 3;
    switch (d->op) {
    case OP_TRAP: case OP_B: nreg = 0; break;
    case OP_LUI: case OP_MOVI: nreg = 1; break;
    default:
        if (d->op >= OP_ADDI && d->op <= OP_TINS) nreg = 2;
        if ((d->op >= OP_LDT && d->op <= OP_STW) || (d->op >= OP_B && d->op < OP_FADD) || d->op == OP_JALR) nreg = 2;
    }
    if (d->op >= OP_DADD && d->op <= OP_DSQRT) {
        /* which fields name a register pair */
        int prd = d->op != OP_DCMP && d->op != OP_DCVTDI && d->op != OP_DCVTDF;
        int prs1 = d->op != OP_DCVTID && d->op != OP_DCVTFD;
        int prs2 = d->op <= OP_DCMP;
        if ((prd && (d->rd < 1 || d->rd > 25)) || (prs1 && (d->rs1 < 1 || d->rs1 > 25)) ||
            (prs2 && (d->rs2 < 1 || d->rs2 > 25)))
            d->op = OP_ILL;
    }
    if ((nreg >= 1 && (d->rd < 0 || d->rd > 26)) ||
        (nreg >= 2 && (d->rs1 < 0 || d->rs1 > 26)) ||
        (nreg >= 3 && (d->rs2 < 0 || d->rs2 > 26)))
        d->op = OP_ILL;
    d->ok = 1;
}

/* a decoded instruction in one word: bit 0 valid, op 1-7, rd 8-12,
 * rs1 13-17, rs2 18-22, take 23-25, link 26, imm 37-63 (signed) */
static inline uint64_t pack(const Dec *d)
{
    return 1 | (uint64_t)(d->op & 127) << 1 | (uint64_t)(d->rd & 31) << 8 |
           (uint64_t)(d->rs1 & 31) << 13 | (uint64_t)(d->rs2 & 31) << 18 |
           (uint64_t)(d->take[0] != 0) << 23 | (uint64_t)(d->take[1] != 0) << 24 |
           (uint64_t)(d->take[2] != 0) << 25 | (uint64_t)(d->link != 0) << 26 |
           (uint64_t)d->imm << 37;
}

static inline void unpack(uint64_t e, Dec *d)
{
    d->ok = 1;
    d->op = (int8_t)(e >> 1 & 127);
    d->rd = (int8_t)(e >> 8 & 31);
    d->rs1 = (int8_t)(e >> 13 & 31);
    d->rs2 = (int8_t)(e >> 18 & 31);
    d->take[0] = (int8_t)(e >> 23 & 1);
    d->take[1] = (int8_t)(e >> 24 & 1);
    d->take[2] = (int8_t)(e >> 25 & 1);
    d->link = (int8_t)(e >> 26 & 1);
    d->imm = (int64_t)e >> 37;
}

/* ---- exceptions ---- */

static void kfault(VM *vm, int cause, int64_t val, int64_t pc)
{
    mon_exit();
    crash_report(vm, cause, val, pc, 0);
    vm->exitcode = 70;
    mach_stop(vm->m, 70);
}

static void exc(VM *vm, int cause, int64_t val, int64_t epc)
{
    if (!vm->umode && cause != EXC_IRQ) { kfault(vm, cause, val, epc); return; }
    vm->estat = vm->nz + 3 * vm->umode + 9 * vm->ie;
    vm->epc = epc;
    vm->ecause = cause;
    vm->eval = val;
    vm->umode = 0;
    vm->ie = 0;
    vm->pc = vm->tvec;
}

/* translate a user virtual address; -1 after raising a fault */
static int64_t xlate(VM *vm, int64_t va, int wr, int64_t cur)
{
    int cause = wr ? EXC_PFLT_W : EXC_PFLT_R;
    int64_t pg = va / PAGE_TRYTES, pte;
    int slot = (int)(pg & 255);
    if (vm->tlb_tag[slot] == pg + 1) {
        pte = vm->tlb_pte[slot];
    } else {
        if (pg >= vm->ptlen) { exc(vm, cause, va, cur); return -1; }
        int64_t pa = vm->ptbr + pg * 3;
        if (pa < 0 || pa + 2 >= vm->memsz) { exc(vm, cause, va, cur); return -1; }
        pte = mem_rw(vm, pa);
        if (pte != 0) { vm->tlb_tag[slot] = pg + 1; vm->tlb_pte[slot] = pte; }
    }
    if (pte == 0 || (pte < 0 && wr)) { exc(vm, cause, va, cur); return -1; }
    /* the whole frame must be in memory: testing phys + 2 here (a word's
     * end) made a tryte access to the last two trytes of the last frame
     * fault, though both are there (the rare 4-hart crash: a fault at
     * page offset 2185 on a mapped page) */
    int64_t base = (pte < 0 ? -pte : pte) * PAGE_TRYTES;
    if (base + PAGE_TRYTES > vm->memsz) { exc(vm, cause, va, cur); return -1; }
    return base + va % PAGE_TRYTES;
}

/* translate without side effects (for diagnostics): -1 if unmapped */
static int64_t peek_xlate(VM *vm, int64_t va)
{
    int64_t pg = va / PAGE_TRYTES, pte;
    if (va < 0 || pg >= vm->ptlen) return -1;
    int64_t pa = vm->ptbr + pg * 3;
    if (pa < 0 || pa + 2 >= vm->memsz) return -1;
    pte = mem_rw(vm, pa);
    if (pte == 0) return -1;
    int64_t base = (pte < 0 ? -pte : pte) * PAGE_TRYTES;
    return base + PAGE_TRYTES <= vm->memsz ? base + va % PAGE_TRYTES : -1;
}

/* resolve a data address: returns physical >= 0, -1 after a fault,
 * -2 for a device register (S mode only) */
static inline __attribute__((always_inline)) int64_t daddr(VM *vm, int64_t va, int word, int wr, int64_t cur)
{
    if (va < 0) {
        if (vm->umode) { exc(vm, EXC_PRIV, va, cur); return -1; }
        return -2;
    }
    if (word && va % 3) { exc(vm, EXC_ALIGN, va, cur); return -1; }
    if (vm->umode) {
        /* the last page used: no TLB hash, no division */
        int64_t base = wr ? vm->wva : vm->rva, off = va - base;
        if (base >= 0 && off >= 0 && off < PAGE_TRYTES - (word ? 2 : 0))
            return (wr ? vm->wpa : vm->rpa) + off;
        int64_t pa = xlate(vm, va, wr, cur);
        if (pa >= 0) {
            int64_t o = va % PAGE_TRYTES;
            if (wr) { vm->wva = va - o; vm->wpa = pa - o; }
            else { vm->rva = va - o; vm->rpa = pa - o; }
        }
        return pa;
    }
    if (va + (word ? 2 : 0) >= vm->memsz) {
        exc(vm, wr ? EXC_PFLT_W : EXC_PFLT_R, va, cur);
        return -1;
    }
    return va;
}

static const char *opname(int op)
{
    switch (op) {
    case OP_HALT: return "HALT"; case OP_TRAP: return "TRAP";
    case OP_RFE: return "RFE"; case OP_WFI: return "WFI"; case OP_NOP: return "NOP";
    case OP_ADD: return "ADD"; case OP_SUB: return "SUB"; case OP_MUL: return "MUL";
    case OP_DIV: return "DIV"; case OP_MOD: return "MOD"; case OP_SHL: return "SHL";
    case OP_CMP: return "CMP"; case OP_TMIN: return "TMIN"; case OP_TMAX: return "TMAX";
    case OP_TMUL: return "TMUL"; case OP_TSUM: return "TSUM"; case OP_TDOT: return "TDOT";
    case OP_ADDI: return "ADDI"; case OP_MULI: return "MULI";
    case OP_DIVI: return "DIVI"; case OP_MODI: return "MODI"; case OP_SHLI: return "SHLI";
    case OP_CMPI: return "CMPI"; case OP_TEXT: return "TEXT"; case OP_TINS: return "TINS";
    case OP_LUI: return "LUI"; case OP_MOVI: return "MOVI"; case OP_LDT: return "LDT";
    case OP_STT: return "STT"; case OP_LDW: return "LDW"; case OP_STW: return "STW";
    case OP_CAS: return "CAS"; case OP_LDTX: return "LDTX"; case OP_STTX: return "STTX";
    case OP_LDWX: return "LDWX"; case OP_STWX: return "STWX";
    case OP_B: return "B"; case OP_JALR: return "JALR";
    case OP_FADD: return "FADD"; case OP_FSUB: return "FSUB"; case OP_FMUL: return "FMUL";
    case OP_FDIV: return "FDIV"; case OP_FCMP: return "FCMP"; case OP_FCVTIF: return "FCVTIF";
    case OP_FCVTFI: return "FCVTFI"; case OP_FNEG: return "FNEG"; case OP_FSQRT: return "FSQRT";
    case OP_DADD: return "DADD"; case OP_DSUB: return "DSUB"; case OP_DMUL: return "DMUL";
    case OP_DDIV: return "DDIV"; case OP_DCMP: return "DCMP"; case OP_DCVTID: return "DCVTID";
    case OP_DCVTDI: return "DCVTDI"; case OP_DCVTFD: return "DCVTFD"; case OP_DCVTDF: return "DCVTDF";
    case OP_DNEG: return "DNEG"; case OP_DSQRT: return "DSQRT";
    }
    return "ILL";
}

/* ---- floating point ---- */

static FV rdf(VM *vm, int r) { return fv_unpack(vm->r[r], 0); }

static FV rdd(VM *vm, int r)
{
    return fv_unpack((__int128)vm->r[r] + (__int128)vm->r[r + 1] * TRI_POW27, 1);
}

static void wrf(VM *vm, int r, FV v)
{
    if (r) vm->r[r] = (int64_t)fv_pack(v, 0);
}

static void wrd(VM *vm, int r, FV v)
{
    __int128 x = fv_pack(v, 1), lo = x % TRI_POW27;
    if (lo > TRI_MAX) lo -= TRI_POW27;
    if (lo < -TRI_MAX) lo += TRI_POW27;
    vm->r[r] = (int64_t)lo;
    vm->r[r + 1] = (int64_t)((x - lo) / TRI_POW27);
}

static void fp_exec(VM *vm, Dec *d)
{
    int op = d->op, dbl = op >= OP_DADD;
    FV a, b;
    switch (op) {
    case OP_FADD: case OP_FSUB: case OP_FMUL: case OP_FDIV: case OP_FCMP:
        a = rdf(vm, d->rs1); b = rdf(vm, d->rs2); break;
    case OP_DADD: case OP_DSUB: case OP_DMUL: case OP_DDIV: case OP_DCMP:
        a = rdd(vm, d->rs1); b = rdd(vm, d->rs2); break;
    case OP_FNEG: case OP_FSQRT: case OP_FCVTFI: case OP_DCVTFD:
        a = rdf(vm, d->rs1); break;
    case OP_DNEG: case OP_DSQRT: case OP_DCVTDI: case OP_DCVTDF:
        a = rdd(vm, d->rs1); break;
    default:
        break;
    }
    switch (op) {
    case OP_FADD: case OP_DADD: a = fv_add(a, b, dbl); break;
    case OP_FSUB: case OP_DSUB: a = fv_add(a, fv_neg(b), dbl); break;
    case OP_FMUL: case OP_DMUL: a = fv_mul(a, b, dbl); break;
    case OP_FDIV: case OP_DDIV: a = fv_div(a, b, dbl); break;
    case OP_FCMP: case OP_DCMP: vm->nz = fv_cmp(a, b); return;
    case OP_FNEG: case OP_DNEG: a = fv_neg(a); break;
    case OP_FSQRT: case OP_DSQRT: a = fv_sqrt(a, dbl); break;
    case OP_FCVTIF: a = fv_from_int(vm->r[d->rs1], 0); break;
    case OP_DCVTID: a = fv_from_int(vm->r[d->rs1], 1); break;
    case OP_FCVTFI: case OP_DCVTDI:
        if (d->rd) vm->r[d->rd] = fv_to_int(a);
        return;
    case OP_DCVTFD: a = fv_convert(a, 1); break;
    case OP_DCVTDF: a = fv_convert(a, 0); wrf(vm, d->rd, a); return;
    }
    if (op == OP_DCVTFD || op == OP_DCVTID || (dbl && op != OP_DCVTDF)) wrd(vm, d->rd, a);
    else wrf(vm, d->rd, a);
}

/* a product wrapped to 27 trits; the 128-bit modulo only on overflow */
static inline int64_t mul27(int64_t a, int64_t b)
{
    int64_t p;
    if (!__builtin_mul_overflow(a, b, &p)) return tri_wrap(p);
    return tri_wrap((int64_t)((__int128)a * b % TRI_POW27));
}

/* the fields of the packed entry e (see pack) */
#define DOP   ((int)(e >> 1 & 127))
#define DRD   ((int)(e >> 8 & 31))
#define DRS1  ((int)(e >> 13 & 31))
#define DRS2  ((int)(e >> 18 & 31))
#define DTAKE(i) ((int)(e >> (23 + (i)) & 1))
#define DLINK ((int)(e >> 26 & 1))
#define DIMM  ((int64_t)e >> 37)
#define SETRD(v) do { if (DRD) r[DRD] = (v); } while (0)
#define ALU(v)   do { int64_t _v = wrap27(v); SETRD(_v); vm->nz = (_v > 0) - (_v < 0); } while (0)

int vm_run(VM *vm)
{
    int64_t *r = vm->r;
    while (__atomic_load_n(&vm->running, __ATOMIC_RELAXED)) {
        if ((vm->steps & 1023) == 0) dev_poll(vm);
        if (vm->ie && vm->anypend) {
            int n = 1;
            while (n < IRQ_N && !vm->pend[n]) n++;
            exc(vm, EXC_IRQ, n, vm->pc);
        }
        int64_t cur = vm->pc, pa;
        if (vm->umode) {
            int64_t off = cur - vm->fva;
            if (vm->fva >= 0 && off >= 0 && off < PAGE_TRYTES - 2 && cur % 3 == 0) {
                pa = vm->fpa + off;                /* same code page as before */
            } else {
                if (cur < 0) { exc(vm, EXC_PRIV, cur, cur); continue; }
                if (cur % 3) { exc(vm, EXC_ALIGN, cur, cur); continue; }
                if ((pa = xlate(vm, cur, 0, cur)) < 0) continue;
                vm->fva = cur - cur % PAGE_TRYTES;
                vm->fpa = pa - cur % PAGE_TRYTES;
            }
        } else {
            if (cur < 0 || cur % 3 || cur + 2 >= vm->memsz) {
                kfault(vm, EXC_PFLT_R, cur, cur);
                break;
            }
            pa = cur;
        }
        uint64_t e = __atomic_load_n(&vm->dc[pa / 3], __ATOMIC_RELAXED);
        if (!e) {
            Dec t;
            decode(&t, mem_rw(vm, pa));
            e = pack(&t);
            __atomic_store_n(&vm->dc[pa / 3], e, __ATOMIC_RELAXED);
        }
        vm->pc = cur + 3;
        vm->steps++;
        vm->usteps += vm->umode;
        if (vm->dbg) {
        if (vm->prof && vm->umode && vm->usteps % 997 == 0)
            fprintf(vm->prof, "%lld %lld\n", (long long)vm->ptbr, (long long)cur);
        if (vm->kprof && !vm->umode && (vm->steps - vm->usteps) % 997 == 0)
            fprintf(vm->kprof, "%d %lld %lld\n", vm->hartid, (long long)cur, (long long)r[REG_LR]);
        if (vm->trace)
            fprintf(stderr, "%c %8lld %-5s rd=%d rs1=%d rs2=%d imm=%lld  r1=%lld sp=%lld\n",
                    vm->umode ? 'U' : 'S', (long long)cur, opname(DOP), DRD,
                    DRS1, DRS2, (long long)DIMM, (long long)r[1],
                    (long long)r[REG_SP]);
        }

        int64_t a, v, p;
        switch (DOP) {
        case OP_NOP: break;
        case OP_HALT:
            if (vm->umode) { exc(vm, EXC_PRIV, DOP, cur); break; }
            vm->exitcode = (int)r[1];
            if (r[1] == 99) { mon_exit(); crash_report(vm, 0, 0, cur, 1); }
            mach_stop(vm->m, (int)r[1]);
            break;
        case OP_TRAP:
            exc(vm, EXC_SYSCALL, DIMM, cur + 3);
            break;
        case OP_RFE: {
            if (vm->umode) { exc(vm, EXC_PRIV, DOP, cur); break; }
            int8_t t[27];
            digits(vm->estat, t);
            vm->nz = t[0];
            vm->umode = t[1] > 0;
            vm->ie = t[2] > 0;
            vm->pc = vm->epc;
            break;
        }
        case OP_WFI:
            if (vm->umode) { exc(vm, EXC_PRIV, DOP, cur); break; }
            if (!vm->anypend) dev_wait(vm);
            break;
        case OP_ADD:  ALU(r[DRS1] + r[DRS2]); break;
        case OP_SUB:  ALU(r[DRS1] - r[DRS2]); break;
        case OP_MUL:  ALU(mul27(r[DRS1], r[DRS2])); break;
        case OP_DIV:
            if (!r[DRS2]) { exc(vm, EXC_DIV0, 0, cur); break; }
            ALU(r[DRS1] / r[DRS2]); break;
        case OP_MOD:
            if (!r[DRS2]) { exc(vm, EXC_DIV0, 0, cur); break; }
            ALU(r[DRS1] % r[DRS2]); break;
        case OP_SHL:  ALU(tshift(r[DRS1], r[DRS2])); break;
        case OP_CMP:  v = r[DRS1] - r[DRS2]; vm->nz = (v > 0) - (v < 0); break;
        case OP_TMIN: case OP_TMAX: case OP_TMUL:
            ALU(tritwise(r[DRS1], r[DRS2], DOP)); break;
        case OP_TSUM: ALU(tsum(r[DRS1])); break;
        case OP_TDOT: ALU(tdot(r[DRS1], r[DRS2])); break;
        case OP_ADDI: ALU(r[DRS1] + DIMM); break;
        case OP_MULI: ALU(mul27(r[DRS1], DIMM)); break;
        case OP_DIVI:
            if (!DIMM) { exc(vm, EXC_DIV0, 0, cur); break; }
            ALU(r[DRS1] / DIMM); break;
        case OP_MODI:
            if (!DIMM) { exc(vm, EXC_DIV0, 0, cur); break; }
            ALU(r[DRS1] % DIMM); break;
        case OP_SHLI: ALU(tshift(r[DRS1], DIMM)); break;
        case OP_CMPI: v = r[DRS1] - DIMM; vm->nz = (v > 0) - (v < 0); break;
        case OP_TEXT: ALU(field_get(r[DRS1], DIMM)); break;
        case OP_TINS: ALU(field_set(r[DRD], r[DRS1], DIMM)); break;
        case OP_LUI:  SETRD(wrap27(DIMM * P12)); break;
        case OP_MOVI: SETRD(DIMM); break;
        case OP_LDT: case OP_LDW: case OP_LDTX: case OP_LDWX: {
            int word = DOP == OP_LDW || DOP == OP_LDWX;
            a = wrap27(r[DRS1] + DIMM + (DOP >= OP_LDTX ? r[DRS2] * (word ? 3 : 1) : 0));
            p = daddr(vm, a, word, 0, cur);
            if (p == -1) break;
            if (p == -2) v = dev_read(vm, a);
            else v = word ? mem_rw(vm, p) : vm->mem[p];
            SETRD(v);
            break;
        }
        case OP_STT: case OP_STW: case OP_STTX: case OP_STWX: {
            int word = DOP == OP_STW || DOP == OP_STWX;
            a = wrap27(r[DRS1] + DIMM + (DOP >= OP_LDTX ? r[DRS2] * (word ? 3 : 1) : 0));
            p = daddr(vm, a, word, 1, cur);
            if (p == -1) break;
            if (p == -2) { dev_write(vm, a, r[DRD]); break; }
            if (vm->dbg && vm->umode && ((vm->watch && a <= vm->watch && vm->watch < a + (word ? 3 : 1)) ||
                              (vm->wval && word && r[DRD] == vm->wval))) {
                int64_t fpa = peek_xlate(vm, r[REG_FP] + 3), caller = 0;
                if (fpa >= 0) caller = mem_rw(vm, fpa);
                fprintf(stderr, "[watch %lld] addr=%lld pc=%lld value=%lld lr=%lld caller=%lld ptbr=%lld\r\n",
                        (long long)vm->watch, (long long)a, (long long)cur, (long long)r[DRD],
                        (long long)r[REG_LR], (long long)caller, (long long)vm->ptbr);
            }
            if (word) mem_ww(vm, p, r[DRD]);
            else { vm->mem[p] = (int16_t)wrap9(r[DRD]); __atomic_store_n(&vm->dc[p / 3], 0, __ATOMIC_RELAXED); }
            break;
        }
        case OP_CAS: {                      /* rd = old word [rs1]; stored rs2 if old == rd */
            a = r[DRS1];
            p = daddr(vm, a, 1, 1, cur);
            if (p == -1) break;
            if (p == -2) { exc(vm, EXC_PRIV, a, cur); break; }
            pthread_mutex_lock(&vm->m->amo);
            int64_t old = mem_rw(vm, p);
            if (old == r[DRD]) mem_ww(vm, p, r[DRS2]);
            pthread_mutex_unlock(&vm->m->amo);
            v = old - r[DRD];
            vm->nz = (v > 0) - (v < 0);
            SETRD(old);
            break;
        }
        case OP_B:
            if (DTAKE(vm->nz + 1)) {
                if (DLINK) r[REG_LR] = cur + 3;
                vm->pc = cur + 3 + DIMM * 3;
            }
            break;
        case OP_JALR:
            a = wrap27(r[DRS1] + DIMM * 3);
            if (a % 3) { exc(vm, EXC_ALIGN, a, cur); break; }
            SETRD(cur + 3);
            vm->pc = a;
            break;
        case OP_FADD: case OP_FSUB: case OP_FMUL: case OP_FDIV: case OP_FCMP:
        case OP_FCVTIF: case OP_FCVTFI: case OP_FNEG: case OP_FSQRT:
        case OP_DADD: case OP_DSUB: case OP_DMUL: case OP_DDIV: case OP_DCMP:
        case OP_DCVTID: case OP_DCVTDI: case OP_DCVTFD: case OP_DCVTDF: case OP_DNEG:
        case OP_DSQRT:
            { Dec t; unpack(e, &t); fp_exec(vm, &t); }
            break;
        default:
            exc(vm, EXC_ILLEGAL, mem_rw(vm, pa), cur);
            break;
        }
    }
    return vm->exitcode;
}
