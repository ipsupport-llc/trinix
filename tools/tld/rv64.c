/* tld_rv64.c - tld's riscv64 target (docs/TOOLCHAIN-RV64.md §3.7-3.9):
 * TOB8 objects and TLIB8 libraries (bytes: "TOB8" or "TLB8", the target
 * 1, then signed LEB128 numbers), the eight relocation kinds, and the
 * executable: a static ELF64 (ET_EXEC, EM_RISCV) with a read-execute
 * PT_LOAD for the text and a read-write one for data and bss, section
 * headers and a symbol table (none with -s); or with -r the flat image
 * from the base to the end.
 *
 * A file is a sequence of byte values: one per byte on the host, one
 * per tryte inside trinix (TOOLCHAIN-TARGETS.md §2.7), so the same
 * getc/putc code serves both. Addresses fit a host long on any host
 * (below 2^38), so layout is plain arithmetic; only an 8-byte field
 * with a negative value would need more, and goes by limbs.
 */
#include "tld.h"
#include "../tas/rv64enc.h"
#ifdef __trinix__
#include <sys/stat.h>
#endif

/* ---- reading ---- */

int rv_rnum(FILE *f, long *v)
{
    long x = 0, p = 1;
    int c, n = 0;
    for (;;) {
        if ((c = getc(f)) == EOF) return 0;
        if (++n > 10) return 0;             /* no 64-bit value needs more: a bad object */
        x += c % 128 * p;
        p = p * 128;
        if (c < 128) break;
    }
    if (c >= 64) x -= p;                /* the sign bit of the last group */
    *v = x;
    return 1;
}

/* "TOB8" (1) or "TLB8" (2), and the target, which must be riscv64 */
int rv_rmagic(FILE *f, long *m)
{
    char b[4];
    long t;
    int c, n = 0;
    while (n < 4 && (c = getc(f)) != EOF) b[n++] = (char)c;
    if (n == 0) return 0;
    *m = -1;
    if (n == 4 && b[0] == 'T' && b[2] == 'B' && b[3] == '8' && (b[1] == 'O' || b[1] == 'L')) {
        if (!rv_rnum(f, &t) || t != 1) die("an object of another target (riscv64 expected)", 0);
        *m = b[1] == 'O' ? 1 : 2;
    }
    return 1;
}

int rv_rstr(FILE *f, char *buf)
{
    long n;
    int c;
    if (!rv_rnum(f, &n) || n < 0 || n > 255) return 0;
    for (long i = 0; i < n; i++) {
        if ((c = getc(f)) == EOF) return 0;
        buf[i] = (char)c;
    }
    buf[n] = 0;
    return 1;
}

int rv_runits(FILE *f, long *u, long n)
{
    int c;
    for (long i = 0; i < n; i++) {
        if ((c = getc(f)) == EOF) return 0;
        u[i] = c;
    }
    return 1;
}

/* ---- writing objects' numbers (tld -A) ---- */

void rv_wnum(FILE *f, long v)
{
    for (;;) {
        long b = rv_mod(v, 128);
        v = rv_fdiv(v, 128);
        if ((v == 0 && b < 64) || (v == -1 && b >= 64)) { putc((int)b, f); return; }
        putc((int)(b + 128), f);
    }
}

void rv_wlibmagic(FILE *f)
{
    fputs("TLB8", f);
    rv_wnum(f, 1);
}

void rv_wstr(FILE *f, char *s)
{
    long n = (long)strlen(s);
    rv_wnum(f, n);
    for (long i = 0; i < n; i++) putc(s[i], f);
}

/* ---- relocations ---- */

static long getw32(long *b, long off) { return b[off] + b[off + 1] * 256 + b[off + 2] * 65536 + b[off + 3] * 16777216L; }

static void putbytes(long *b, long off, long v, int n)
{
    for (int i = 0; i < n; i++) {
        b[off + i] = v % 256;
        v = v / 256;
    }
}

static void range(struct obj *o, struct rel *r, long v, char *what)
{
    fprintf(stderr, "tld: %s: %s %ld out of range for %s\n", o->file, r->tname ? r->tname : "local", v, what);
    errors++;
}

/* a relocation of kind r->kind at r->off, to the address s (S + A) */
void rv_patch(struct obj *o, struct rel *r, long s)
{
    long *b = o->buf[r->sec], p = o->addr[r->sec] + r->off, v = s - p, w;
    if (r->off < 0 || r->off + (r->kind == RV_ABS64 || r->kind == RV_CALL ? 8 : 4) > o->size[r->sec]) {
        fprintf(stderr, "tld: %s: relocation outside its section\n", o->file);
        errors++;
        return;
    }
    switch (r->kind) {
    case RV_ABS64:                       /* two's complement, by 32-bit limbs */
        putbytes(b, r->off, rv_mod(s, RV_P32), 4);
        putbytes(b, r->off + 4, rv_mod(rv_fdiv(s, RV_P32), RV_P32), 4);
        return;
    case RV_ABS32:
        if (!rv_fits(s, -2147483648L, 4294967295L)) { range(o, r, s, "a 32-bit word"); return; }
        putbytes(b, r->off, rv_mod(s, RV_P32), 4);
        return;
    case RV_CALL:                        /* auipc, then jalr relative to it */
        if (!rv_fits(rv_hi20(v), -524288, 524287)) { range(o, r, v, "a call"); return; }
        putbytes(b, r->off, rv_set_u(getw32(b, r->off), rv_hi20(v)), 4);
        putbytes(b, r->off + 4, rv_set_i(getw32(b, r->off + 4), rv_lo12(v)), 4);
        return;
    case RV_HI20:
        if (!rv_fits(rv_hi20(v), -524288, 524287)) { range(o, r, v, "a PC-relative address"); return; }
        putbytes(b, r->off, rv_set_u(getw32(b, r->off), rv_hi20(v)), 4);
        return;
    case RV_LO12_I: case RV_LO12_S:       /* relative to the anchor's auipc */
        v = s - (o->addr[r->sec] + r->anchor);
        w = getw32(b, r->off);
        putbytes(b, r->off, r->kind == RV_LO12_I ? rv_set_i(w, rv_lo12(v)) : rv_set_s(w, rv_lo12(v)), 4);
        return;
    case RV_BRANCH:
        if (!rv_fits(v, -4096, 4094) || v % 2) { range(o, r, v, "a branch"); return; }
        putbytes(b, r->off, rv_set_b(getw32(b, r->off), v), 4);
        return;
    case RV_JAL:
        if (!rv_fits(v, -1048576, 1048574) || v % 2) { range(o, r, v, "a jump"); return; }
        putbytes(b, r->off, rv_set_j(getw32(b, r->off), v), 4);
        return;
    }
    fprintf(stderr, "tld: %s: unknown relocation kind %d\n", o->file, r->kind);
    errors++;
}

/* ---- the executable ---- */

static void le(FILE *f, long v, int n)          /* v >= 0 */
{
    for (int i = 0; i < n; i++) {
        putc((int)(v % 256), f);
        v = v / 256;
    }
}

static void zeros(FILE *f, long n) { while (n-- > 0) putc(0, f); }

/* the bytes of section sec from address a to end: each object's part
 * at its address, zeros between (alignment) and for bss */
static void section(FILE *f, int sec, long a, long end)
{
    for (struct obj *o = objs; o; o = o->next) {
        if (!o->used || !o->size[sec]) continue;
        zeros(f, o->addr[sec] - a);
        for (long k = 0; k < o->size[sec]; k++) putc(sec < 2 ? (int)o->buf[sec][k] : 0, f);
        a = o->addr[sec] + o->size[sec];
    }
    zeros(f, end - a);
}

/* a symbol's name in the table: module$name for a local one */
static long namelen(struct obj *o, struct lsym *y)
{
    return (long)strlen(y->name) + (y->global ? 0 : (long)strlen(o->mod) + 1) + 1;
}

/* the symbols, locals (compiler labels .L, .S... left out) then
 * globals, as ELF wants. what 0: count them (and their names' bytes in
 * *pos), 1: write the entries (names from *pos on), 2: write the names */
static long syms(FILE *f, int globals, int what, long *pos)
{
    long n = 0;
    for (struct obj *o = objs; o; o = o->next) {
        if (!o->used) continue;
        for (int i = 0; i < o->nsym; i++) {
            struct lsym *y = &o->syms[i];
            if (y->name[0] == '.' || y->global != globals) continue;
            n++;
            if (what == 2) {
                if (!y->global) fprintf(f, "%s$", o->mod);
                fputs(y->name, f);
                putc(0, f);
                continue;
            }
            if (what == 1) {
                le(f, *pos, 4);
                putc(globals * 16 + (y->sec == 0 ? 2 : 1), f);    /* bind; FUNC or OBJECT */
                putc(0, f);
                le(f, y->sec + 1, 2);                              /* .text .data .bss */
                le(f, o->addr[y->sec] + y->off, 8);
                le(f, 0, 8);
            }
            *pos += namelen(o, y);
        }
    }
    return n;
}

static void shdr(FILE *f, long name, long type, long flags, long addr, long off, long size,
                 long link, long info, long align, long entsize)
{
    le(f, name, 4);
    le(f, type, 4);
    le(f, flags, 8);
    le(f, addr, 8);
    le(f, off, 8);
    le(f, size, 8);
    le(f, link, 4);
    le(f, info, 4);
    le(f, align, 8);
    le(f, entsize, 8);
}

static char shnames[] = "\0.text\0.data\0.bss\0.symtab\0.strtab\0.shstrtab";

void rv_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase)
{
    (void)pbase;   /* only the ELF writer's -p (x86-64's kernel) */
    FILE *f = fopen(out, "wb");
    if (!f) die("cannot write", out);
    if (raw) {
        section(f, 0, base, etext);
        section(f, 1, etext, edata);
        section(f, 2, edata, end);
        fclose(f);
        return;
    }
    long toff = 4096 + rv_mod(base, 4096), doff = toff + (dbase - base);
    long symoff = (doff + (edata - dbase) + 7) / 8 * 8;        /* .symtab is 8-aligned, as its header says */
    long strsize = 1;                    /* the names, after an empty one */
    long nloc = 1 + syms(f, 0, 0, &strsize), nsym = nloc + syms(f, 1, 0, &strsize);
    long stroff = symoff + 24 * nsym;
    long shstroff = stroff + strsize, shoff = (shstroff + (long)sizeof shnames + 7) / 8 * 8;
    /* the ELF header */
    fputs("\177ELF", f);
    putc(2, f); putc(1, f); putc(1, f);                  /* 64-bit, little-endian, version 1 */
    zeros(f, 9);
    le(f, 2, 2);                                         /* ET_EXEC */
    le(f, 243, 2);                                       /* EM_RISCV */
    le(f, 1, 4);
    le(f, eaddr, 8);
    le(f, 64, 8);                                        /* program headers */
    le(f, strip ? 0 : shoff, 8);
    le(f, 0, 4);                                         /* flags: no C, soft-float ABI */
    le(f, 64, 2);
    le(f, 56, 2);
    le(f, 2, 2);
    le(f, 64, 2);
    le(f, strip ? 0 : 7, 2);
    le(f, strip ? 0 : 6, 2);
    /* text RX; data and bss RW */
    le(f, 1, 4); le(f, 5, 4); le(f, toff, 8); le(f, base, 8); le(f, base, 8);
    le(f, etext - base, 8); le(f, etext - base, 8); le(f, 4096, 8);
    le(f, 1, 4); le(f, 6, 4); le(f, doff, 8); le(f, dbase, 8); le(f, dbase, 8);
    le(f, edata - dbase, 8); le(f, end - dbase, 8); le(f, 4096, 8);
    zeros(f, toff - 176);
    section(f, 0, base, etext);
    zeros(f, dbase - etext);
    section(f, 1, dbase, edata);
    if (!strip) {
        long pos = 1;
        zeros(f, symoff - (doff + (edata - dbase)));
        zeros(f, 24);                    /* symbol 0 */
        syms(f, 0, 1, &pos);
        syms(f, 1, 1, &pos);
        putc(0, f);
        syms(f, 0, 2, &pos);
        syms(f, 1, 2, &pos);
        fwrite(shnames, 1, sizeof shnames, f);
        zeros(f, shoff - shstroff - (long)sizeof shnames);
        shdr(f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        shdr(f, 1, 1, 6, base, toff, etext - base, 0, 0, 4, 0);
        shdr(f, 7, 1, 3, dbase, doff, edata - dbase, 0, 0, 8, 0);
        shdr(f, 13, 8, 3, edata, doff + (edata - dbase), end - edata, 0, 0, 8, 0);
        shdr(f, 18, 2, 0, 0, symoff, 24 * nsym, 5, nloc, 8, 24);
        shdr(f, 26, 3, 0, 0, stroff, strsize, 0, 0, 1, 0);
        shdr(f, 34, 3, 0, 0, shstroff, sizeof shnames, 0, 0, 1, 0);
    }
    if (fclose(f) != 0) die("cannot write", out);
#ifdef __trinix__                      /* in trinix, executables are executable */
    chmod(out, 0755);
#endif
}
