/* diff - compare files line by line (trinix's own; diff.h has the map):
 *
 *   diff [-bdiNqrw] [-c | -e | -f | -u | -C N | -U N] FILE1 FILE2
 *
 * prints what changes FILE1 into FILE2; - is standard input; when one
 * operand is a directory and the other a file, the file of the same
 * name in the directory; two directories are compared name by name
 * (dir.c). Exit status 0: no differences, 1: some, 2: trouble. */
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "diff.h"

struct opts o;
int indir;                      /* dir.c: name each pair that differs */

static void usage(void)
{
    fprintf(stderr, "usage: diff [-bdiNqrw] [-c | -e | -f | -u | -C N | -U N] FILE1 FILE2\n");
    exit(2);
}

/* -C and -U's N; more context than a file can have lines is cut to
 * what output.c's sums (a line number plus N, 2N) cannot overflow */
static long count(char *s)
{
    char *e;
    long n;
    errno = 0;
    n = strtol(s, &e, 10);
    if (!*s || *e || n < 0 || errno) {
        fprintf(stderr, "diff: invalid context length: %s\n", s);
        exit(2);
    }
    return n > LONG_MAX / 4 ? LONG_MAX / 4 : n;
}

char *joinpath(char *dir, char *name)
{
    long n = strlen(dir);
    char *p = xmalloc(n + strlen(name) + 2);
    strcpy(p, dir);
    if (n == 0 || dir[n - 1] != '/') strcat(p, "/");
    strcat(p, name);
    return p;
}

/* compare two files (a missing one is empty: -N) */
int difffiles(char *p1, char *p2, int missing1, int missing2)
{
    struct file f1, f2;
    struct change *ch;
    char *del, *ins;
    long nch;
    int st = 1;
    f1.name = p1; f1.missing = missing1;
    f2.name = p2; f2.missing = missing2;
    if (readfile(&f1, p1) < 0) return 2;
    if (readfile(&f2, p2) < 0) { freefile(&f1); return 2; }
    if (f1.size == f2.size && memcmp(f1.buf, f2.buf, f1.size) == 0) {
        st = 0;
    } else if (f1.binary || f2.binary) {
        printf("%s %s and %s differ\n", o.format == F_BRIEF ? "Files" : "Binary files", p1, p2);
    } else {
        classify(&f1, &f2);
        if (sametext(&f1, &f2)) st = 0;
        else if (o.format == F_BRIEF) printf("Files %s and %s differ\n", p1, p2);
        else {
            del = xmalloc(f1.n + 1);
            ins = xmalloc(f2.n + 1);
            lcs(&f1, &f2, del, ins);
            nch = changes(&f1, &f2, del, ins, &ch);
            if (indir) printf("diff %s%s%s %s\n", o.optwords, *o.optwords ? " " : "", p1, p2);
            output(&f1, &f2, ch, nch);
            free(ch);
            free(del);
            free(ins);
        }
    }
    freefile(&f1);
    freefile(&f2);
    return st;
}

int main(int argc, char **argv)
{
    struct stat s1, s2;
    int c, i, st, d1, d2, m1 = 0, m2 = 0;
    long n = 1;
    char *p1, *p2, *b;
    o.format = F_NORMAL;
    while ((c = getopt(argc, argv, "bcC:defiNqruU:w")) != -1) {
        switch (c) {
        case 'b': o.blanks = 1; break;
        case 'c': o.format = F_CONTEXT; o.context = 3; break;
        case 'C': o.format = F_CONTEXT; o.context = count(optarg); break;
        case 'd': o.minimal = 1; break;
        case 'e': o.format = F_ED; break;
        case 'f': o.format = F_FORWARD; break;
        case 'i': o.icase = 1; break;
        case 'N': o.newfile = 1; break;
        case 'q': o.format = F_BRIEF; break;
        case 'r': o.recurse = 1; break;
        case 'u': o.format = F_UNIFIED; o.context = 3; break;
        case 'U': o.format = F_UNIFIED; o.context = count(optarg); break;
        case 'w': o.allblanks = 1; break;
        default: usage();
        }
    }
    if (argc - optind != 2) usage();
    for (i = 1; i < optind; i++) n += strlen(argv[i]) + 1;
    o.optwords = xmalloc(n);
    o.optwords[0] = 0;
    for (i = 1; i < optind; i++) {
        if (i > 1) strcat(o.optwords, " ");
        strcat(o.optwords, argv[i]);
    }
    p1 = argv[optind];
    p2 = argv[optind + 1];
    if (strcmp(p1, "-") == 0) { d1 = 0; s1.st_mode = 0; }
    else if (stat(p1, &s1) < 0) {
        if (!o.newfile || errno != ENOENT) { fprintf(stderr, "diff: %s: %s\n", p1, strerror(errno)); return 2; }
        m1 = 1; d1 = 0;
    } else d1 = S_ISDIR(s1.st_mode);
    if (strcmp(p2, "-") == 0) { d2 = 0; s2.st_mode = 0; }
    else if (stat(p2, &s2) < 0) {
        if (!o.newfile || errno != ENOENT || m1) { fprintf(stderr, "diff: %s: %s\n", p2, strerror(errno)); return 2; }
        m2 = 1; d2 = 0;
    } else d2 = S_ISDIR(s2.st_mode);
    if (m1 && d2) d1 = 1;                       /* -N: a missing directory is empty */
    if (m2 && d1) d2 = 1;
    if (d1 && d2) st = diffdirs(p1, p2, m1, m2);
    else if (d1 || d2) {
        char *dir = d1 ? p1 : p2, *file = d1 ? p2 : p1;
        if (strcmp(file, "-") == 0) { fprintf(stderr, "diff: cannot compare - with a directory\n"); return 2; }
        struct stat sb;
        int mb;
        b = strrchr(file, '/');
        b = joinpath(dir, b ? b + 1 : file);
        mb = o.newfile && stat(b, &sb) < 0 && errno == ENOENT;   /* -N: missing in the directory is empty */
        st = d1 ? difffiles(b, p2, mb, 0) : difffiles(p1, b, 0, mb);
    } else st = difffiles(p1, p2, m1, m2);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "diff: standard output: %s\n", strerror(errno));
        return 2;
    }
    return st;
}
