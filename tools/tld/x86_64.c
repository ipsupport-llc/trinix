/* x86_64.c - tld's x86-64 target (docs/PORT-X86-64.md §2):
 * TOB8 objects and TLIB8 libraries (bytes: "TOB8" or "TLB8", the target
 * 2, then signed LEB128 numbers), the three relocation kinds of
 * tools/tas/x86enc.h, and the executable: a static ELF64 (ET_EXEC,
 * EM_X86_64) with a read-execute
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
#include "../tas/x86enc.h"
#ifdef __trinix__
#include <sys/stat.h>
#endif

/* ---- reading ---- */

int x_rnum(FILE *f, long *v)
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
int x_rmagic(FILE *f, long *m)
{
    char b[4];
    long t;
    int c, n = 0;
    while (n < 4 && (c = getc(f)) != EOF) b[n++] = (char)c;
    if (n == 0) return 0;
    *m = -1;
    if (n == 4 && b[0] == 'T' && b[2] == 'B' && b[3] == '8' && (b[1] == 'O' || b[1] == 'L')) {
        if (!x_rnum(f, &t) || t != 2) die("an object of another target (x86_64 expected)", 0);
        *m = b[1] == 'O' ? 1 : 2;
    }
    return 1;
}

int x_rstr(FILE *f, char *buf)
{
    long n;
    int c;
    if (!x_rnum(f, &n) || n < 0 || n > 255) return 0;
    for (long i = 0; i < n; i++) {
        if ((c = getc(f)) == EOF) return 0;
        buf[i] = (char)c;
    }
    buf[n] = 0;
    return 1;
}

int x_runits(FILE *f, long *u, long n)
{
    int c;
    for (long i = 0; i < n; i++) {
        if ((c = getc(f)) == EOF) return 0;
        u[i] = c;
    }
    return 1;
}

/* ---- writing objects' numbers (tld -A) ---- */

void x_wnum(FILE *f, long v)
{
    for (;;) {
        long b = x_mod(v, 128);
        v = x_fdiv(v, 128);
        if ((v == 0 && b < 64) || (v == -1 && b >= 64)) { putc((int)b, f); return; }
        putc((int)(b + 128), f);
    }
}

void x_wlibmagic(FILE *f)
{
    fputs("TLB8", f);
    x_wnum(f, 2);
}

void x_wstr(FILE *f, char *s)
{
    long n = (long)strlen(s);
    x_wnum(f, n);
    for (long i = 0; i < n; i++) putc(s[i], f);
}

/* ---- relocations ---- */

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
void x_patch(struct obj *o, struct rel *r, long s)
{
    long *b = o->buf[r->sec], p = o->addr[r->sec] + r->off, v = s - p - 4;
    if (r->off < 0 || r->off + (r->kind == X_ABS64 ? 8 : 4) > o->size[r->sec]) {
        fprintf(stderr, "tld: %s: relocation outside its section\n", o->file);
        errors++;
        return;
    }
    switch (r->kind) {
    case X_ABS64:                       /* two's complement, by 32-bit limbs */
        putbytes(b, r->off, x_mod(s, X_P32), 4);
        putbytes(b, r->off + 4, x_mod(x_fdiv(s, X_P32), X_P32), 4);
        return;
    case X_ABS32:
        if (!x_fits(s, -2147483648L, 4294967295L)) { range(o, r, s, "a 32-bit word"); return; }
        putbytes(b, r->off, x_mod(s, X_P32), 4);
        return;
    case X_PC32:                        /* a rel32 or rip-relative field */
        if (!x_fits(v, -2147483648L, 2147483647L)) { range(o, r, v, "a PC-relative field"); return; }
        putbytes(b, r->off, x_mod(v, X_P32), 4);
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

void x_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase)
{
    FILE *f = fopen(out, "wb");
    if (!f) die("cannot write", out);
    if (raw) {
        section(f, 0, base, etext);
        section(f, 1, etext, edata);
        section(f, 2, edata, end);
        fclose(f);
        return;
    }
    long toff = 4096 + x_mod(base, 4096), doff = toff + (dbase - base);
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
    le(f, 62, 2);                                        /* EM_X86_64 */
    le(f, 1, 4);
    le(f, eaddr, 8);
    le(f, 64, 8);                                        /* program headers */
    le(f, strip ? 0 : shoff, 8);
    le(f, 0, 4);                                         /* flags */
    le(f, 64, 2);
    le(f, 56, 2);
    le(f, 2, 2);
    le(f, 64, 2);
    le(f, strip ? 0 : 7, 2);
    le(f, strip ? 0 : 6, 2);
    /* text RX; data and bss RW. -p: the load addresses are the virtual
     * ones shifted to the physical base (the x86-64 kernel's) */
    long ptext = pbase >= 0 ? pbase : base, pdata = pbase >= 0 ? pbase + (dbase - base) : dbase;
    le(f, 1, 4); le(f, 5, 4); le(f, toff, 8); le(f, base, 8); le(f, ptext, 8);
    le(f, etext - base, 8); le(f, etext - base, 8); le(f, 4096, 8);
    le(f, 1, 4); le(f, 6, 4); le(f, doff, 8); le(f, dbase, 8); le(f, pdata, 8);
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
        shdr(f, 1, 1, 6, base, toff, etext - base, 0, 0, 16, 0);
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
