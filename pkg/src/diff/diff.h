/* diff.h - trinix's diff (pkg/src/diff): what its files share.
 *
 * diff.c   options, operands, a pair of files, the exit status
 * input.c  reading a file into lines; comparing lines under -b, -i, -w
 * myers.c  which lines changed: Myers' O(ND) algorithm, linear space
 * output.c the changes as normal, -e, -f, -c and -u output
 * dir.c    two directories, -r and -N
 *
 * Text is lines of chars: a char is a code point on trivm and a byte of
 * UTF-8 on binary machines (riscv64, the host); only -i needs whole
 * code points and decodes UTF-8 there. */
#ifndef DIFF_H
#define DIFF_H
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>

/* output formats */
enum { F_NORMAL, F_ED, F_FORWARD, F_CONTEXT, F_UNIFIED, F_BRIEF };

struct opts {
    int format;
    long context;           /* -C, -U: lines of context */
    int blanks;             /* -b: runs of blanks are one, at the end none */
    int allblanks;          /* -w: blanks do not count */
    int icase;              /* -i: case does not count */
    int recurse, newfile;   /* -r, -N */
    int minimal;            /* -d: no bound on the search */
    char *optwords;         /* the options as given, for -r's "diff OPTS A B" */
};
extern struct opts o;

/* a line: its text without the newline; nonl when it is the last one
 * and has none; cls, its class: lines that compare equal share one */
struct line { char *s; long len; long cls; int nonl; };

/* a file read whole */
struct file {
    char *name;             /* as it is printed */
    char *buf; long size;
    struct line *ln; long n;
    int binary;             /* a NUL in its first block */
    int missing;            /* -N: absent, taken as empty */
    int isstdin;
    struct stat st;
};

/* a change: lines a..b-1 of the first file became c..d-1 of the second
 * (0-based, half-open; a == b is an insertion, c == d a deletion) */
struct change { long a, b, c, d; };

/* input.c */
int readfile(struct file *f, char *path);            /* 0, or -1 with a message */
void freefile(struct file *f);
void classify(struct file *f1, struct file *f2);     /* sets ln[].cls */
int sametext(struct file *f1, struct file *f2);      /* every line equal */
void *xmalloc(long n);
void *xrealloc(void *p, long n);

/* myers.c: marks the lines that are not in the longest common
 * subsequence it finds (del[] of the first file, ins[] of the second) */
void lcs(struct file *f1, struct file *f2, char *del, char *ins);

/* output.c */
long changes(struct file *f1, struct file *f2, char *del, char *ins, struct change **cp);
void output(struct file *f1, struct file *f2, struct change *ch, long nch);

/* diff.c and dir.c */
int difffiles(char *p1, char *p2, int missing1, int missing2);   /* 0 1 2 */
int diffdirs(char *d1, char *d2, int missing1, int missing2);    /* 0 1 2 */
char *joinpath(char *dir, char *name);
#endif
