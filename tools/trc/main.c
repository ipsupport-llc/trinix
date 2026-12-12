/* main.c - trc driver.
 *
 *   trc [--target=NAME] [-I dir]... [-D name[=val]]... [-o out.tas] file.c
 *
 * Writes tas assembly for the target (target.c; trivm, the default, is
 * the only one so far). Predefines the target's macros (__trivm__ for
 * the ternary machine), __trinix__ (the OS) and __TRC__ (this
 * compiler). The default include directory is /usr/include (inside
 * trinix); on the host pass -I os/include.
 */
#include "trc.h"

int main(int argc, char **argv)
{
    char *in = 0, *outname = 0, *defs = "";
    int i;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) outname = argv[++i];
        else if (!strncmp(a, "--target=", 9)) {
            T = target_find(a + 9);
            if (!T) {
                fprintf(stderr, "trc: unknown target %s (known: %s)\n", a + 9, target_names());
                return 2;
            }
        }
        else if (a[0] == '-' && a[1] == 'I') {
            char *d = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : 0);
            if (!d || nincdirs >= MAXINCDIRS - 1) {
                fprintf(stderr, "trc: -I needs a directory (at most %d include paths)\n", MAXINCDIRS - 1);
                return 2;
            }
            incdirs[nincdirs++] = d;
        } else if (a[0] == '-' && a[1] == 'D') {   /* -D NAME=VALUE: "#define NAME VALUE" */
            char *d = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : "");
            char *eq = strchr(d, '=');
            long n = (long)strlen(defs) + (long)strlen(d) + 16;
            char *more = xalloc(n);
            if (eq) snprintf(more, n, "%s#define %.*s %s\n", defs, (int)(eq - d), d, eq + 1);
            else snprintf(more, n, "%s#define %s 1\n", defs, d);
            defs = more;
        } else if (a[0] == '-') {
            fprintf(stderr, "usage: trc [--target=NAME] [-I dir] [-D name[=val]] [-o out.tas] file.c\n");
            return 2;
        } else in = a;
    }
    if (!in) { fprintf(stderr, "usage: trc [--target=NAME] [-I dir] [-D name[=val]] [-o out.tas] file.c\n"); return 2; }
    incdirs[nincdirs++] = "/usr/include";

    target_init();                            /* types; the machine's macros (docs/ARCH.md) */
    define_macro_str("__trinix__", "1");      /* the OS */
    define_macro_str("__TRC__", "1");

    out = outname ? fopen(outname, "w") : stdout;
    if (!out) { fprintf(stderr, "trc: cannot write %s\n", outname); return 1; }
    be_file_begin(in);
    lex_open(in);
    if (*defs) lex_open_text("<command line>", defs);   /* read first */
    next();
    while (tok->kind != T_EOF) toplevel();
    emit_tentative();
    be_strings();
    be_file_end();
    out_flush();
    /* a full disk must not leave a cut-off .tas behind as if all went well */
    if (ferror(out) | (out != stdout ? fclose(out) : fflush(out))) {
        fprintf(stderr, "trc: cannot write %s (disk full?)\n", outname ? outname : "standard output");
        nerrors++;
    }
    if (nerrors) {
        if (outname) remove(outname);
        return 1;
    }
    return 0;
}
