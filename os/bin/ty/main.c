/* ty - the Tryton compiler (docs/TRYTON.md).
 *
 *   ty FILE.ty [args]        compile and run
 *   ty -c FILE.ty [-o prog]  build an executable
 *   ty -C FILE.ty            print the generated C
 *
 * The C goes to /tmp and is built by cc (trc, tas, tld; the runtime is
 * in libc). On the host only -C is useful (tests/ty/run.sh). */
#include "ty.h"
#include <unistd.h>
#include <sys/wait.h>

static char *readfile(char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "ty: cannot open %s\n", path); exit(2); }
    long cap = 4096, n = 0;
    char *s = xalloc(cap);
    int c;
    while ((c = getc(f)) != EOF) {
        if (n + 2 > cap) {
            char *t = xalloc(cap * 2);
            memcpy(t, s, n);
            s = t;
            cap *= 2;
        }
        s[n++] = (char)c;
    }
    s[n] = 0;
    fclose(f);
    return s;
}

/* run prog with argv (argv[0] may differ from prog) */
static int run(char *prog, char **argv)
{
    int pid = fork();
    if (pid < 0) { perror("ty: fork"); return 1; }
    if (pid == 0) {
        execvp(prog, argv);
        fprintf(stderr, "ty: cannot run %s\n", prog);
        _exit(127);
    }
    int st;
    waitpid(pid, &st, 0);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return WEXITSTATUS(st);
}

static void usage(void)
{
    fprintf(stderr, "usage: ty FILE.ty [args]      compile and run\n"
                    "       ty -c FILE.ty [-o prog] build an executable\n"
                    "       ty -C FILE.ty           print the C\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int mode = 'r', i = 1;
    char *out = 0, *file = 0;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-C")) mode = 'C';
        else if (!strcmp(a, "-c")) mode = 'c';
        else if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (a[0] == '-' && a[1]) usage();
        else { file = a; i++; break; }
    }
    if (!file) usage();
    if (mode == 'c')
        for (; i < argc; i++) {
            if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
            else usage();
        }
    srcname = file;
    lex(readfile(file), 1);
    Node *prog = parse_file();
    Buf code;
    code.s = 0;
    code.n = code.cap = 0;
    gen_program(prog, &code);
    if (mode == 'C') {
        fputs(bstr(&code), stdout);
        return 0;
    }
    char cfile[64], exe[64];
    sprintf(cfile, "/tmp/ty%d.c", getpid());
    sprintf(exe, "/tmp/ty%d", getpid());
    FILE *f = fopen(cfile, "w");
    if (!f) { fprintf(stderr, "ty: cannot write %s\n", cfile); return 2; }
    fputs(bstr(&code), f);
    fclose(f);
    if (mode == 'c' && !out) {
        /* FILE.ty -> FILE */
        long n = strlen(file);
        out = xstrdup(file);
        if (n > 3 && !strcmp(file + n - 3, ".ty")) out[n - 3] = 0;
        else { out = xalloc(n + 5); strcpy(out, file); strcat(out, ".out"); }
    }
    char *cc[8];
    int nc = 4;
    cc[0] = "cc"; cc[1] = "-o"; cc[2] = mode == 'c' ? out : exe; cc[3] = cfile;
    if (uses_tls || uses_crypto) cc[nc++] = "/usr/lib/libtls.a";     /* ssl, https, hashlib: ports/tls */
    if (uses_sqlite) cc[nc++] = "/usr/lib/libsqlite3.a";              /* sqlite3: ports/sqlite */
    if (uses_zlib) cc[nc++] = "/usr/lib/libz.a";                      /* zlib: ports/gzip */
    cc[nc] = 0;
    int r = run(cc[0], cc);
    unlink(cfile);
    if (r) { fprintf(stderr, "ty: cc failed on the generated C (a ty bug)\n"); return 2; }
    if (mode == 'c') return 0;
    char **av = xalloc((argc - i + 2) * sizeof(char *));
    av[0] = file;                       /* sys.argv[0] is the script, as in Python */
    for (int k = 0; i + k < argc; k++) av[k + 1] = argv[i + k];
    r = run(exe, av);
    unlink(exe);
    return r;
}
