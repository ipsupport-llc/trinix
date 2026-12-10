/* tld.c - the linker. Objects (tas output) -> an executable.
 *
 *   tld [--target=trivm|riscv64|x86_64] [-o out] [-r] [-s] [-b base] [-e entry] [-M map] files...
 *   tld -A lib.a objects...       make an indexed library (tldar.h)
 *   tld -A lib.a @LIST            the same, the object names in the file LIST
 *   -K map                        take the symbols of a link map (tld -M) as
 *                                 defined: a kernel module links against the
 *                                 running kernel's /boot/kernel.map
 *
 * A file named *.a is a library: its members are concatenated objects
 * and only those that define a still-undefined symbol are linked.
 * Default layout (user program): text at base 2187 (page 1, so page 0
 * stays unmapped and catches null pointers), data at the next page
 * boundary, bss after data. -r gives a raw layout for the BIOS and the
 * kernel: text, data and bss packed together from -b (default 0).
 *
 * Linker symbols: _text _etext _data _edata _bss _end.
 * Formats: docs/TOOLCHAIN.md. Written in the C subset trc compiles.
 *
 * This file is the core (reading, resolution, layout, maps; tldar.h the
 * libraries); what the target decides is in tld_trivm.c: the numbers of
 * its object format (TOB3, TLIB), its page, its relocation kinds and
 * its executable format (TRX); and in tld_rv64.c for riscv64 (TOB8 and
 * TLIB8 in bytes, sections aligned as their objects ask, the eight
 * relocation kinds, a static ELF64 executable whose text is at
 * 0x80000000 unless -b says otherwise: docs/TOOLCHAIN-RV64.md §3.7-3.9).
 * trivm is the default.
 */
#include "tld.h"

static struct obj *lastobj;
static struct gsym *gtab[HASH];
int errors;
struct obj *objs;
/* limits of a sane object (a malformed one is refused, not believed) */
#define MAXSEC   (1L << 34)
#define MAXCOUNT (1L << 24)

/* without --target: the machine it runs on, in trinix; else trivm */
#if defined(__trinix__) && defined(__riscv)
static int target = TGT_RV64;
#elif defined(__trinix__) && defined(__x86_64__)
static int target = TGT_X86_64;
#else
static int target = TGT_TRIVM;
#endif

/* ---- the target ---- */

/* riscv64's objects and libraries start with 4 bytes and the target
 * (rv_rmagic); its positions and spans are bytes */
static int in_num(FILE *f, long *v)
{
    switch (target) { case TGT_TRIVM: return tv_rnum(f, v); case TGT_RV64: return rv_rnum(f, v); case TGT_X86_64: return x_rnum(f, v); }
    return 0;
}

static int in_magic(FILE *f, long *v)
{
    switch (target) { case TGT_TRIVM: return tv_rnum(f, v); case TGT_RV64: return rv_rmagic(f, v); case TGT_X86_64: return x_rmagic(f, v); }
    return 0;
}

static int in_str(FILE *f, char *buf)
{
    switch (target) { case TGT_TRIVM: return tv_rstr(f, buf); case TGT_RV64: return rv_rstr(f, buf); case TGT_X86_64: return x_rstr(f, buf); }
    return 0;
}

static int in_units(FILE *f, long *u, long n)
{
    switch (target) { case TGT_TRIVM: return tv_runits(f, u, n); case TGT_RV64: return rv_runits(f, u, n); case TGT_X86_64: return x_runits(f, u, n); }
    return 0;
}

static long in_pos(FILE *f) { switch (target) { case TGT_TRIVM: return tv_pos(f); } return ftell(f); }
static void in_seek(FILE *f, long pos) { switch (target) { case TGT_TRIVM: tv_seek(f, pos); return; } fseek(f, pos, SEEK_SET); }
static long unit_span(long units) { switch (target) { case TGT_TRIVM: return tv_span(units); } return units; }
static long obj_magic(void) { switch (target) { case TGT_TRIVM: return tv_obj_magic(); } return 1; }
static long lib_magic(void) { switch (target) { case TGT_TRIVM: return tv_lib_magic(); } return 2; }

static void out_libmagic(FILE *f)
{
    switch (target) { case TGT_TRIVM: tv_wnum(f, tv_lib_magic()); return; case TGT_RV64: rv_wlibmagic(f); return; case TGT_X86_64: x_wlibmagic(f); return; }
}

static void out_num(FILE *f, long v)
{
    switch (target) { case TGT_TRIVM: tv_wnum(f, v); return; case TGT_RV64: rv_wnum(f, v); return; case TGT_X86_64: x_wnum(f, v); return; }
}

static void out_str(FILE *f, char *s)
{
    switch (target) { case TGT_TRIVM: tv_wstr(f, s); return; case TGT_RV64: rv_wstr(f, s); return; case TGT_X86_64: x_wstr(f, s); return; }
}

static long page(void) { switch (target) { case TGT_TRIVM: return tv_page(); case TGT_RV64: case TGT_X86_64: return 4096; } return 1; }

static void write_exe(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
                      int raw, int strip, long pbase)
{
    switch (target) {
    case TGT_TRIVM: tv_write(out, eaddr, base, etext, dbase, edata, end, raw, strip, pbase); return;
    case TGT_RV64: rv_write(out, eaddr, base, etext, dbase, edata, end, raw, strip, pbase); return;
    case TGT_X86_64: x_write(out, eaddr, base, etext, dbase, edata, end, raw, strip, pbase); return;
    }
}

void die(char *msg, char *arg)
{
    fprintf(stderr, "tld: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
    exit(1);
}

static char *xstrdup(char *s)
{
    char *p = malloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static int hashstr(char *s)
{
    long h = 0;
    while (*s) {
        long c = *s;
        if (c < 0) c = -c;
        h = (h * 31 + c) % 1000003;
        s++;
    }
    return (int)(h % HASH);
}

static struct gsym *glookup(char *name)
{
    struct gsym *g;
    for (g = gtab[hashstr(name)]; g; g = g->next)
        if (!strcmp(g->name, name)) return g;
    return 0;
}

static struct gsym *gdefine(char *name, struct obj *o, int sec, long off)
{
    struct gsym *g = glookup(name);
    if (g) {
        fprintf(stderr, "tld: duplicate symbol %s (%s and %s)\n", name,
                g->o ? g->o->file : "linker", o ? o->file : "linker");
        errors++;
        return g;
    }
    int h = hashstr(name);
    g = malloc(sizeof(struct gsym));
    memset(g, 0, sizeof(struct gsym));
    g->name = xstrdup(name);
    g->o = o;
    g->sec = sec;
    g->off = off;
    g->next = gtab[h];
    gtab[h] = g;
    return g;
}


/* ---- object reader (TOB3, docs/TOOLCHAIN.md) ---- */

static FILE *inf;
static char *infile;

static long rword(void)
{
    long v;
    if (!in_num(inf, &v)) die("truncated object", infile);
    return v;
}

static char *rstr(void)
{
    char buf[256];
    if (!in_str(inf, buf)) die("truncated object", infile);
    return xstrdup(buf);
}


static void alloc_sections(struct obj *o)
{
    for (int i = 0; i < 2; i++) {
        o->buf[i] = malloc((o->size[i] + 1) * sizeof(long));
        memset(o->buf[i], 0, (o->size[i] + 1) * sizeof(long));
    }
}

static void read_sections(struct obj *o)
{
    for (int i = 0; i < 2; i++)
        if (!in_units(inf, o->buf[i], o->size[i])) die("truncated object", infile);
}

/* one object, after its magic word. A library member's sections are
 * skipped and read later, if the member is linked. */
static struct obj *read_obj(int lib)
{
    struct obj *o = malloc(sizeof(struct obj));
    memset(o, 0, sizeof(struct obj));
    o->file = infile;
    o->secpos = -1;
    o->mod = rstr();
    /* an object is checked as it is read: a malformed one is an error
     * here, not a write outside a buffer later */
    for (int i = 0; i < 3; i++) {
        o->size[i] = rword();
        o->align[i] = target != TGT_TRIVM ? rword() : 1;      /* TOB8: and its alignment */
        if (o->align[i] < 1 || o->align[i] > 65536) die("bad section alignment", infile);
        if (o->size[i] < 0 || o->size[i] > MAXSEC) die("bad section size", infile);
    }
    long nsym = rword();
    if (nsym < 0 || nsym > MAXCOUNT) die("bad symbol count", infile);
    o->nsym = (int)nsym;
    o->syms = malloc((o->nsym + 1) * sizeof(struct lsym));
    for (int i = 0; i < o->nsym; i++) {
        struct lsym *y = &o->syms[i];
        y->name = rstr();
        y->sec = (int)rword();
        y->off = rword();
        y->global = (int)rword();
        if (y->sec < 0 || y->sec > 2 || y->off < 0 || y->off > o->size[y->sec]) die("bad symbol", infile);
    }
    long next_ = rword();
    if (next_ < 0 || next_ > MAXCOUNT) die("bad external count", infile);
    o->next_ = (int)next_;
    o->exts = malloc((o->next_ + 1) * sizeof(char *));
    for (int i = 0; i < o->next_; i++) o->exts[i] = rstr();
    long nrel = rword();
    if (nrel < 0 || nrel > MAXCOUNT) die("bad relocation count", infile);
    o->nrel = (int)nrel;
    o->rels = malloc((o->nrel + 1) * sizeof(struct rel));
    for (int i = 0; i < o->nrel; i++) {
        struct rel *r = &o->rels[i];
        r->sec = (int)rword();
        r->off = rword();
        r->kind = (int)rword();
        r->tsec = (int)rword();
        r->tname = r->tsec < 0 ? rstr() : 0;
        r->add = rword();
        r->anchor = -1;
        if (target == TGT_RV64 && (r->kind == 5 || r->kind == 6)) r->anchor = rword();  /* LO12 */
        if (r->sec < 0 || r->sec > 2 || r->off < 0 || r->off > o->size[r->sec] || r->tsec > 2 ||
            (r->anchor != -1 && (r->anchor < 0 || r->anchor > o->size[r->sec])))
            die("bad relocation", infile);
    }
    if (lib) {
        o->secpos = in_pos(inf);
        in_seek(inf, o->secpos + unit_span(o->size[0]) + unit_span(o->size[1]));
    } else {
        alloc_sections(o);
        read_sections(o);
    }
    return o;
}

static void add_obj(struct obj *o)
{
    if (lastobj) lastobj->next = o; else objs = o;
    lastobj = o;
}

static void read_index(char *path);

static void read_file(char *path, int lib)
{
    long magic;
    inf = fopen(path, "rb");
    if (!inf) die("cannot open", path);
    infile = path;
    int n = 0;
    while (in_magic(inf, &magic)) {
        if (magic == lib_magic() && !n) {           /* indexed library */
            read_index(path);
            fclose(inf);
            return;
        }
        if (magic != obj_magic())
            die(target != TGT_TRIVM ? "not a TOB8 object or TLIB8 library" :
                "not a TOB3 object or TLIB library (rebuild it)", path);
        struct obj *o = read_obj(lib);
        o->lib = lib;
        o->used = !lib;
        add_obj(o);
        n++;
    }
    fclose(inf);
    if (!n) die("empty input", path);
}

/* the sections of the library members resolve() pulled in */
static void load_members(void)
{
    for (struct obj *o = objs; o; o = o->next) {
        if (!o->used || !o->lib || o->buf[0]) continue;   /* loaded whole */
        alloc_sections(o);
        if (o->secpos < 0) continue;
        inf = fopen(o->file, "rb");
        if (!inf) die("cannot open", o->file);
        infile = o->file;
        in_seek(inf, o->secpos);
        read_sections(o);
        fclose(inf);
    }
}

/* ---- resolution ---- */

static void define_globals(struct obj *o)
{
    for (int i = 0; i < o->nsym; i++)
        if (o->syms[i].global) gdefine(o->syms[i].name, o, o->syms[i].sec, o->syms[i].off);
}

static char *linker_syms[6] = {"_text", "_etext", "_data", "_edata", "_bss", "_end"};

#include "tldar.h"

/* ---- layout and patching ---- */

static long symaddr(struct obj *o, struct rel *r, int *ok)
{
    *ok = 1;
    if (r->tsec >= 0) return o->addr[r->tsec] + r->add;
    struct gsym *g = glookup(r->tname);
    if (!g) {
        fprintf(stderr, "tld: %s: undefined symbol %s\n", o->file, r->tname);
        errors++;
        *ok = 0;
        return 0;
    }
    if (!g->o) return g->val + r->add;
    return g->o->addr[g->sec] + g->off + r->add;
}


static void patch(struct obj *o, struct rel *r)
{
    int ok;
    long s = symaddr(o, r, &ok);
    if (!ok) return;
    if (r->sec > 1) die("relocation in bss", o->file);
    switch (target) { case TGT_TRIVM: tv_patch(o, r, s); return; case TGT_RV64: rv_patch(o, r, s); return; case TGT_X86_64: x_patch(o, r, s); return; }
}

/* a placed at the next multiple of al (trivm's sections: al = 1) */
static long alignup(long a, long al) { return (a + al - 1) / al * al; }

static long pageup(long a) { return (a + page() - 1) / page() * page(); }

/* -K: the global symbols of a link map, "address name" lines (local
 * ones are mangled module$name and skipped), defined at their
 * addresses; the header and object lines have other shapes */
static void load_kmap(char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    if (!f) die("cannot open", path);
    while (fgets(line, sizeof line, f)) {
        char *p = line, *e;
        long a = strtol(p, &e, 10);
        if (e == p) continue;
        while (*e == ' ') e++;
        char *name = e;
        while (*e && *e != ' ' && *e != '\n') e++;
        if (*e == ' ' || e == name || strchr(name, '$')) continue;   /* not "addr name" */
        *e = 0;
        if (glookup(name)) continue;
        int linker = 0;
        for (int k = 0; k < 6; k++) if (!strcmp(name, linker_syms[k])) linker = 1;
        if (linker) continue;
        gdefine(name, 0, -1, 0)->val = a;
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    char *out = "a.out", *entry = "_start", *map = 0, *kmap = 0;
    int strip = 0;
    long base = -1, pbase = -1;
    int raw = 0, i;
    struct obj *o;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-b") && i + 1 < argc) {   /* decimal, or 0x... */
            char *e;
            base = strtol(argv[++i], &e, 0);
            if (*e || base < 0) die("bad base", argv[i]);
        }
        else if (!strcmp(a, "-p") && i + 1 < argc) {   /* the physical load base (ELF paddr), when it is not -b */
            char *e;
            pbase = strtol(argv[++i], &e, 0);
            if (*e || pbase < 0) die("bad physical base", argv[i]);
        }
        else if (!strcmp(a, "-e") && i + 1 < argc) entry = argv[++i];
        else if (!strcmp(a, "-M") && i + 1 < argc) map = argv[++i];
        else if (!strcmp(a, "-s")) strip = 1;
        else if (!strcmp(a, "-K") && i + 1 < argc) kmap = argv[++i];
        else if (!strcmp(a, "-A") && i + 1 < argc) {  /* tld -A lib.a objects... */
            /* --target may come anywhere on the line: take it first */
            for (int k = i + 2; k < argc; k++)
                if (!strncmp(argv[k], "--target=", 9)) {
                    if (!strcmp(argv[k] + 9, "trivm")) target = TGT_TRIVM;
                    else if (!strcmp(argv[k] + 9, "riscv64")) target = TGT_RV64;
                    else if (!strcmp(argv[k] + 9, "x86_64")) target = TGT_X86_64;
                    else die("unknown target (known: trivm riscv64 x86_64)", argv[k] + 9);
                    argv[k] = 0;
                }
            int n = 0;
            for (int k = i + 2; k < argc; k++) if (argv[k]) argv[i + 2 + n++] = argv[k];
            make_archive(argv[i + 1], argv + i + 2, n);
            return 0;
        }
        else if (!strcmp(a, "-r")) raw = 1;
        else if (!strncmp(a, "--target=", 9)) {
            if (!strcmp(a + 9, "trivm")) target = TGT_TRIVM;
            else if (!strcmp(a + 9, "riscv64")) target = TGT_RV64;
            else if (!strcmp(a + 9, "x86_64")) target = TGT_X86_64;
            else die("unknown target (known: trivm riscv64 x86_64)", a + 9);
        }
        else if (a[0] == '-') die("usage: tld [--target=trivm|riscv64|x86_64] [-o out] [-r] [-s] [-b base] [-p physbase] [-e entry] [-M map] files... | tld -A lib.a objects...", 0);
        else {
            int n = (int)strlen(a);
            read_file(a, n > 2 && a[n - 2] == '.' && a[n - 1] == 'a');
        }
    }
    if (!objs) die("no input files", 0);
    if (base < 0) base = raw ? 0 : target == TGT_RV64 ? 2147483648L : target == TGT_X86_64 ? 4194304L : page();   /* riscv64: RAM; x86_64: the usual 4 MiB */
    if (kmap) load_kmap(kmap);
    resolve();
    load_members();

    long a = base;
    for (o = objs; o; o = o->next) if (o->used) { a = alignup(a, o->align[0]); o->addr[0] = a; a += o->size[0]; }
    long etext = a;
    long dbase = raw ? a : pageup(a);
    a = dbase;
    for (o = objs; o; o = o->next) if (o->used) { a = alignup(a, o->align[1]); o->addr[1] = a; a += o->size[1]; }
    long edata = a;
    for (o = objs; o; o = o->next) if (o->used) { a = alignup(a, o->align[2]); o->addr[2] = a; a += o->size[2]; }
    long end = a;
    long vals[6];
    vals[0] = base; vals[1] = etext; vals[2] = dbase; vals[3] = edata;
    vals[4] = edata; vals[5] = end;
    for (i = 0; i < 6; i++) glookup(linker_syms[i])->val = vals[i];

    for (o = objs; o; o = o->next)
        if (o->used)
            for (i = 0; i < o->nrel; i++) patch(o, &o->rels[i]);
    struct gsym *e = glookup(entry);
    if (!e) { fprintf(stderr, "tld: entry symbol %s undefined\n", entry); errors++; }
    if (errors) exit(1);
    long eaddr = e->o ? e->o->addr[e->sec] + e->off : e->val;

    write_exe(out, eaddr, base, etext, dbase, edata, end, raw, strip, pbase);

    if (map) {
        FILE *m = fopen(map, "w");
        if (!m) die("cannot write", map);
        fprintf(m, "entry %ld  text %ld..%ld  data %ld..%ld  bss ..%ld\n",
                eaddr, base, etext, dbase, edata, end);
        for (o = objs; o; o = o->next) {
            if (!o->used) continue;
            fprintf(m, "%8ld %8ld %8ld  %s%s%s%s\n", o->addr[0], o->addr[1], o->addr[2], o->file,
                    o->lib ? "(" : "", o->lib ? o->mod : "", o->lib ? ")" : "");
            for (i = 0; i < o->nsym; i++) {
                struct lsym *y = &o->syms[i];
                if (y->global) fprintf(m, "%8ld  %s\n", o->addr[y->sec] + y->off, y->name);
                else fprintf(m, "%8ld  %s$%s\n", o->addr[y->sec] + y->off, o->mod, y->name);
            }
        }
        fclose(m);
    }
    return 0;
}

