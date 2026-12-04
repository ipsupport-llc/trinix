/* output.c - the changes as text: normal (POSIX's default), -e (an ed
 * script, last change first), -f (forward, not for ed), -c and -C
 * (copied context), -u and -U (unified context). A line without a
 * newline at the end of its file is followed by "\ No newline at end
 * of file" in normal, context and unified output, as patch reads it;
 * an ed script cannot say that, and the line gets one. */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "diff.h"

/* the changes, from the marks myers.c left: runs of deleted lines of
 * the first file and inserted lines of the second between equal ones */
long changes(struct file *f1, struct file *f2, char *del, char *ins, struct change **cp)
{
    long i = 0, j = 0, n = 0, cap = 16;
    struct change *ch = xmalloc(cap * sizeof *ch);
    while (i < f1->n || j < f2->n) {
        if (i < f1->n && j < f2->n && !del[i] && !ins[j]) { i++; j++; continue; }
        if (n == cap) { cap *= 2; ch = xrealloc(ch, cap * sizeof *ch); }
        ch[n].a = i; ch[n].c = j;
        while (i < f1->n && del[i]) i++;
        while (j < f2->n && ins[j]) j++;
        ch[n].b = i; ch[n].d = j;
        if (ch[n].a == i && ch[n].c == j) {     /* unequal counts of equal lines */
            fprintf(stderr, "diff: internal error: lines out of step\n");
            exit(2);
        }
        n++;
    }
    *cp = ch;
    return n;
}

static void text(char *prefix, struct line *l, int nonl)
{
    fputs(prefix, stdout);
    fwrite(l->s, 1, l->len, stdout);
    putchar('\n');
    if (nonl && l->nonl) fputs("\\ No newline at end of file\n", stdout);
}

/* lines LO..HI (1-based), SEP between: "5" or "5,7" */
static void range(long lo, long hi, int sep)
{
    if (lo >= hi) printf("%ld", hi);
    else printf("%ld%c%ld", lo, sep, hi);
}

static void normal(struct file *f1, struct file *f2, struct change *ch, long nch)
{
    long n, i;
    for (n = 0; n < nch; n++) {
        struct change *c = &ch[n];
        if (c->a == c->b) printf("%ld", c->a);
        else range(c->a + 1, c->b, ',');
        putchar(c->a == c->b ? 'a' : c->c == c->d ? 'd' : 'c');
        if (c->c == c->d) printf("%ld", c->c);
        else range(c->c + 1, c->d, ',');
        putchar('\n');
        for (i = c->a; i < c->b; i++) text("< ", &f1->ln[i], 1);
        if (c->a < c->b && c->c < c->d) fputs("---\n", stdout);
        for (i = c->c; i < c->d; i++) text("> ", &f2->ln[i], 1);
    }
}

/* -e: last change first, so the line numbers of the rest still hold;
 * a line that is a lone "." would end ed's input: it goes in as ".."
 * and an s command takes the dot back off. -f: first change first,
 * the letter before the lines, no escape */
static void ed(struct file *f1, struct file *f2, struct change *ch, long nch, int forward)
{
    long k, i;
    (void)f1;
    for (k = 0; k < nch; k++) {
        struct change *c = &ch[forward ? k : nch - 1 - k];
        int letter = c->a == c->b ? 'a' : c->c == c->d ? 'd' : 'c';
        if (forward) {
            putchar(letter);
            if (c->a == c->b) printf("%ld", c->a); else range(c->a + 1, c->b, ' ');
        } else {
            if (c->a == c->b) printf("%ld", c->a); else range(c->a + 1, c->b, ',');
            putchar(letter);
        }
        putchar('\n');
        if (letter == 'd') continue;
        long dots = 0;
        for (i = c->c; i < c->d; i++) {
            struct line *l = &f2->ln[i];
            int dot = !forward && l->len == 1 && l->s[0] == '.';
            if (dot) { dots++; fputs("..\n", stdout); }
            else text("", l, 0);
        }
        fputs(".\n", stdout);
        for (i = c->c; dots && i < c->d; i++) {
            struct line *l = &f2->ln[i];
            if (l->len == 1 && l->s[0] == '.') printf("%lds/.//\n", c->a + 1 + i - c->c);
        }
    }
}

/* the header line's time: -c "Tue Dec  1 11:30:52 2026", -u
 * "2026-12-01 11:30:52.589973146 -0700" (POSIX's forms) */
static void stamp(struct file *f)
{
    time_t t = f->st.st_mtime;
    struct tm *tm = localtime(&t);
    char buf[64];
    long ns, off;
#ifdef __APPLE__
    ns = f->st.st_mtimespec.tv_nsec;
#else
    ns = f->st.st_mtim.tv_nsec;
#endif
    if (f->missing) ns = 0;
    if (o.format == F_CONTEXT) {
        strftime(buf, sizeof buf, "%a %b %e %H:%M:%S %Y", tm);
        fputs(buf, stdout);
        return;
    }
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", tm);
    off = tm->tm_gmtoff / 60;
    printf("%s.%09ld %c%02ld%02ld", buf, ns, off < 0 ? '-' : '+',
           (off < 0 ? -off : off) / 60, (off < 0 ? -off : off) % 60);
}

static void header(struct file *f1, struct file *f2)
{
    int u = o.format == F_UNIFIED;
    printf("%s %s\t", u ? "---" : "***", f1->name);
    stamp(f1);
    printf("\n%s %s\t", u ? "+++" : "---", f2->name);
    stamp(f2);
    putchar('\n');
}

/* one hunk: changes h[0..n-1] with o.context lines around them */
static void hunk(struct file *f1, struct file *f2, struct change *h, long n)
{
    long C = o.context, s1, e1, s2, e2, i, k;
    int dels = 0, adds = 0;
    s1 = h[0].a - C < 0 ? 0 : h[0].a - C;
    s2 = h[0].c - (h[0].a - s1);
    e1 = h[n - 1].b + C > f1->n ? f1->n : h[n - 1].b + C;
    e2 = h[n - 1].d + (e1 - h[n - 1].b);
    for (k = 0; k < n; k++) {
        if (h[k].a < h[k].b) dels = 1;
        if (h[k].c < h[k].d) adds = 1;
    }
    if (o.format == F_UNIFIED) {
        printf("@@ -");
        if (e1 - s1 == 1) printf("%ld", s1 + 1); else printf("%ld,%ld", e1 > s1 ? s1 + 1 : s1, e1 - s1);
        printf(" +");
        if (e2 - s2 == 1) printf("%ld", s2 + 1); else printf("%ld,%ld", e2 > s2 ? s2 + 1 : s2, e2 - s2);
        printf(" @@\n");
        for (i = s1, k = 0; k < n; k++) {
            for (; i < h[k].a; i++) text(" ", &f1->ln[i], 1);
            for (; i < h[k].b; i++) text("-", &f1->ln[i], 1);
            for (long j = h[k].c; j < h[k].d; j++) text("+", &f2->ln[j], 1);
        }
        for (; i < e1; i++) text(" ", &f1->ln[i], 1);
        return;
    }
    fputs("***************\n*** ", stdout);
    range(s1 + 1, e1, ',');
    fputs(" ****\n", stdout);
    if (dels) {
        for (i = s1, k = 0; k < n; k++) {
            for (; i < h[k].a; i++) text("  ", &f1->ln[i], 1);
            for (; i < h[k].b; i++) text(h[k].c < h[k].d ? "! " : "- ", &f1->ln[i], 1);
        }
        for (; i < e1; i++) text("  ", &f1->ln[i], 1);
    }
    fputs("--- ", stdout);
    range(s2 + 1, e2, ',');
    fputs(" ----\n", stdout);
    if (adds) {
        for (i = s2, k = 0; k < n; k++) {
            for (; i < h[k].c; i++) text("  ", &f2->ln[i], 1);
            for (; i < h[k].d; i++) text(h[k].a < h[k].b ? "! " : "+ ", &f2->ln[i], 1);
        }
        for (; i < e2; i++) text("  ", &f2->ln[i], 1);
    }
}

void output(struct file *f1, struct file *f2, struct change *ch, long nch)
{
    long k, first;
    switch (o.format) {
    case F_NORMAL: normal(f1, f2, ch, nch); return;
    case F_ED: ed(f1, f2, ch, nch, 0); return;
    case F_FORWARD: ed(f1, f2, ch, nch, 1); return;
    }
    header(f1, f2);
    /* changes closer than 2 * context lines share a hunk */
    for (first = 0, k = 1; k <= nch; k++) {
        if (k < nch && ch[k].a - ch[k - 1].b <= 2 * o.context) continue;
        hunk(f1, f2, ch + first, k - first);
        first = k;
    }
}
