/* tld_trivm.c - tld's trivm target: TOB3 objects and TLIB libraries as
 * word streams (wio.h), the 2187-tryte page, the four relocation kinds
 * (balanced fields, word offsets for branches), and the TRX executable
 * with its symbol table.
 */
#include "tld.h"
#include "../wio.h"
#ifdef __trinix__
#include <sys/stat.h>
#endif

#define PAGE 2187L

enum { R_I12 = 1, R_U17, R_B17, R_W27 };


/* symbol table after the data (the loader stops before it): SYM_MAGIC,
 * count, then per symbol: address, section (0 text, 1 data, 2 bss),
 * name length, the name packed 3 characters per word. Local symbols
 * are named module$name; compiler labels (.L1, .S2, ...) are left out. */
#define SYM_MAGIC 4782971L

static void put_name(FILE *f, char *a, char *b)
{
    char buf[256];
    long n, k;
    if (a) snprintf(buf, sizeof buf, "%s$%s", a, b);
    else snprintf(buf, sizeof buf, "%s", b);
    n = (long)strlen(buf);
    put_word(f, n);
    for (k = 0; k < n; k += 3) {
        long c0 = buf[k], c1 = k + 1 < n ? buf[k + 1] : 0, c2 = k + 2 < n ? buf[k + 2] : 0;
        put_word(f, c0 + c1 * P9V + c2 * P9V * P9V);
    }
}


static void put_symtab(FILE *f)
{
    struct obj *o;
    long n = 0;
    int i, pass;
    for (pass = 0; pass < 2; pass++) {
        if (pass) { put_word(f, SYM_MAGIC); put_word(f, n); }
        for (o = objs; o; o = o->next) {
            if (!o->used) continue;
            for (i = 0; i < o->nsym; i++) {
                struct lsym *y = &o->syms[i];
                if (y->name[0] == '.') continue;
                if (!pass) { n++; continue; }
                put_word(f, o->addr[y->sec] + y->off);
                put_word(f, y->sec);
                put_name(f, y->global ? 0 : o->mod, y->name);
            }
        }
    }
}

int tv_rnum(FILE *f, long *v) { return get_word(f, v); }
int tv_rstr(FILE *f, char *buf) { return get_str(f, buf); }
int tv_runits(FILE *f, long *u, long n) { return get_trytes(f, u, n); }
long tv_pos(FILE *f) { return word_pos(f); }
void tv_seek(FILE *f, long pos) { seek_word(f, pos); }
long tv_span(long trytes) { return (trytes + 2) / 3; }
long tv_obj_magic(void) { return OBJ_MAGIC; }
long tv_lib_magic(void) { return LIB_MAGIC; }
void tv_wnum(FILE *f, long v) { put_word(f, v); }
void tv_wstr(FILE *f, char *s) { put_str(f, s); }
long tv_page(void) { return PAGE; }

static long field(long w, long mod) { return bal(w, mod); }

static long getw_(long *b, long off) { return b[off] + b[off + 1] * P9V + b[off + 2] * P9V * P9V; }

static void putw_(long *b, long off, long v)
{
    long t0 = bal(v, P9V), r = (v - t0) / P9V, t1 = bal(r, P9V);
    b[off] = t0;
    b[off + 1] = t1;
    b[off + 2] = bal((r - t1) / P9V, P9V);
}


/* a relocation of kind r->kind at r->off, to the address s */
void tv_patch(struct obj *o, struct rel *r, long s)
{
    long v, w;
    long *b = o->buf[r->sec];
    if (r->off < 0 || r->off + 3 > o->size[r->sec]) {      /* a word: three trytes */
        fprintf(stderr, "tld: %s: relocation outside its section\n", o->file);
        errors++;
        return;
    }
    w = getw_(b, r->off);
    if (r->kind == R_W27) { putw_(b, r->off, s); return; }
    if (r->kind == R_B17) {
        long p = o->addr[r->sec] + r->off;
        v = (s - (p + 3)) / 3;
        if ((s - (p + 3)) % 3) {
            fprintf(stderr, "tld: %s: misaligned branch target\n", o->file);
            errors++;
        }
    } else v = s;
    long lim = r->kind == R_I12 ? 265720L : 64570081L;
    long mod = r->kind == R_I12 ? 531441L : 129140163L;
    if (v > lim || v < -lim) {
        fprintf(stderr, "tld: %s: value %ld out of range for %s field (%s)\n",
                o->file, v, r->kind == R_I12 ? "12-trit" : "17-trit",
                r->tname ? r->tname : "local");
        errors++;
        return;
    }
    putw_(b, r->off, w - field(w, mod) + v);
}

/* TRX: the header, text and data (the whole image with -r), then the
 * symbol table unless -s */
void tv_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase)
{
    (void)pbase;   /* only the ELF writer's -p (x86-64's kernel) */
    struct obj *o;
    FILE *f = fopen(out, "wb");
    if (!f) die("cannot write", out);
    long ntext = (etext - base) / 3, ndata = (edata - dbase) / 3, nbss = (end - edata) / 3;
    if (raw) { ntext = (end - base) / 3; ndata = 0; nbss = 0; }
    put_word(f, TRX_MAGIC);
    put_word(f, eaddr);
    put_word(f, base);
    put_word(f, ntext);
    put_word(f, dbase);
    put_word(f, ndata);
    put_word(f, nbss);
    put_word(f, raw);
    for (int s = 0; s < 3; s++) {
        if (!raw && s == 2) break;
        for (o = objs; o; o = o->next) {
            if (!o->used) continue;
            if (s < 2) put_trytes(f, o->buf[s], o->size[s]);   /* no word round trip */
            else for (long k = 0; k < o->size[s]; k += 3) put_word(f, 0);
        }
    }
    if (!raw && !strip) put_symtab(f);
    fclose(f);
#ifdef __trinix__                      /* in trinix, executables are executable */
    chmod(out, 0755);
#endif
}
