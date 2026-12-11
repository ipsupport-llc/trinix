/* dir.c - two directories, name by name in sorted order: files of the
 * same name are compared (each that differs named first by a "diff
 * OPTIONS A B" line), directories of the same name are gone into with
 * -r ("Common subdirectories" without), a name in one directory only
 * is "Only in DIR: NAME", or with -N compared with an empty file (a
 * directory, with -r, with an empty directory). */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "diff.h"

extern int indir;

/* the directories gone into, to notice a loop through symbolic links */
struct seen { dev_t dev; ino_t ino; struct seen *up; };
static struct seen *top;

static int cmpname(const void *a, const void *b)
{
    return strcmp(*(char **)a, *(char **)b);
}

/* the names in DIR, sorted, without . and ..; -1 when it cannot be read */
static long names(char *dir, char ***out)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    long n = 0, cap = 32;
    char **v;
    if (!d) {
        fprintf(stderr, "diff: %s: %s\n", dir, strerror(errno));
        return -1;
    }
    v = xmalloc(cap * sizeof *v);
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (n == cap) { cap *= 2; v = xrealloc(v, cap * sizeof *v); }
        v[n] = xmalloc(strlen(e->d_name) + 1);
        strcpy(v[n++], e->d_name);
    }
    closedir(d);
    qsort(v, n, sizeof *v, cmpname);
    *out = v;
    return n;
}

static char *kind(struct stat *s)
{
    return S_ISDIR(s->st_mode) ? "directory" : S_ISREG(s->st_mode) ? "regular file" : "special file";
}

/* one name of the merged lists: in the first directory (in1), the
 * second (in2) or both */
static int entry(char *d1, char *d2, char *name, int in1, int in2)
{
    char *a = joinpath(d1, name), *b = joinpath(d2, name);
    struct stat sa, sb;
    int st = 0;
    char *bad = in1 && stat(a, &sa) < 0 ? a : in2 && stat(b, &sb) < 0 ? b : 0;
    if (bad) {
        fprintf(stderr, "diff: %s: %s\n", bad, strerror(errno));
        st = 2;
    } else if (in1 && in2) {
        if (S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode)) {
            if (o.recurse) st = diffdirs(a, b, 0, 0);
            else printf("Common subdirectories: %s and %s\n", a, b);
        } else if (S_ISDIR(sa.st_mode) || S_ISDIR(sb.st_mode)) {
            printf("File %s is a %s while file %s is a %s\n", a, kind(&sa), b, kind(&sb));
            st = 1;
        } else if (!S_ISREG(sa.st_mode) || !S_ISREG(sb.st_mode)) {
            printf("File %s is not a regular file or directory and was skipped\n",
                   S_ISREG(sa.st_mode) ? b : a);
        } else st = difffiles(a, b, 0, 0);
    } else {
        struct stat *s = in1 ? &sa : &sb;
        if (o.newfile && S_ISREG(s->st_mode)) st = difffiles(a, b, !in1, !in2);
        else if (o.newfile && o.recurse && S_ISDIR(s->st_mode)) st = diffdirs(a, b, !in1, !in2);
        else {
            printf("Only in %s: %s\n", in1 ? d1 : d2, name);
            st = 1;
        }
    }
    free(a);
    free(b);
    return st;
}

/* compare D1 and D2; a missing one (-N) has no names */
int diffdirs(char *d1, char *d2, int missing1, int missing2)
{
    char **v1 = 0, **v2 = 0;
    long n1 = 0, n2 = 0, i = 0, j = 0;
    int st = 0, r, c;
    struct stat s;
    struct seen me, *p;
    char *real = missing1 ? d2 : d1;
    if (stat(real, &s) == 0) {
        for (p = top; p; p = p->up)
            if (p->dev == s.st_dev && p->ino == s.st_ino) {
                fprintf(stderr, "diff: %s: a directory loop\n", real);
                return 2;
            }
        me.dev = s.st_dev; me.ino = s.st_ino;
    } else { me.dev = 0; me.ino = 0; }
    me.up = top;
    top = &me;
    indir = 1;
    if (!missing1 && (n1 = names(d1, &v1)) < 0) { st = 2; n1 = 0; }
    if (!missing2 && (n2 = names(d2, &v2)) < 0) { st = 2; n2 = 0; }
    while (i < n1 || j < n2) {
        c = i >= n1 ? 1 : j >= n2 ? -1 : strcmp(v1[i], v2[j]);
        r = entry(d1, d2, c <= 0 ? v1[i] : v2[j], c <= 0, c >= 0);
        if (r > st) st = r;
        if (c <= 0) free(v1[i++]);
        if (c >= 0) free(v2[j++]);
    }
    free(v1);
    free(v2);
    top = me.up;
    return st;
}
