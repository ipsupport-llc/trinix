/* myers.c - which lines changed: a longest common subsequence of the
 * two files' lines, found by Myers' O(ND) algorithm ("An O(ND)
 * Difference Algorithm and Its Variations", 1986) in its linear-space
 * form: search from both ends at once for a point on a shortest edit
 * path, then solve the two halves on either side of it.
 *
 * Lines compare by class (input.c). Before the search, a line whose
 * class does not occur in the other file is a change at once and is
 * left out, which makes very different files cheap. The search keeps,
 * for each diagonal k = x - y of the edit graph, the furthest point a
 * path of d edits reaches from the start (fv) and from the end (bv).
 * When the two meet, the meeting point splits the problem. A search
 * that has gone BOUND edits deep without meeting splits at the point
 * that got furthest instead: the result is then still a correct diff,
 * only perhaps not the shortest (-d searches without the bound). */
#include <stdlib.h>
#include "diff.h"

#define BOUND 1024

static long *A, *B;             /* the classes of the lines searched */
static long *fv, *bv;           /* by diagonal, offset per problem */
static char *rdel, *rins;       /* the result, for A and B */

struct box { long x0, x1, y0, y1; };

/* a point on a shortest path from (x0, y0) to (x1, y1), both of which
 * it is not; the problem has no common first or last line and no
 * empty side */
static void split(long x0, long x1, long y0, long y1, long *xm, long *ym)
{
    long N = x1 - x0, M = y1 - y0, delta = N - M, d, k, x, y, a, b;
    int odd = delta % 2 != 0;
    long *f = fv + M + 1, *r = bv + M + 1;      /* f[k], r[k]: k from -M-1 to N+1 */
    long *P = A + x0, *Q = B + y0;
    for (k = -M - 1; k <= N + 1; k++) { f[k] = -1; r[k] = N + 1; }
    for (d = 0; d <= N + M; d++) {
        long lo = -d < -M ? -M : -d, hi = d > N ? N : d;
        if ((lo - d) % 2 != 0) lo++;
        if ((hi - d) % 2 != 0) hi--;
        for (k = lo; k <= hi; k += 2) {         /* forward, from (0, 0) */
            if (d == 0) x = 0;
            else {
                a = f[k + 1] >= 0 && f[k + 1] - (k + 1) < M ? f[k + 1] : -1;  /* down */
                b = f[k - 1] >= 0 && f[k - 1] < N ? f[k - 1] + 1 : -1;        /* right */
                x = a > b ? a : b;
                if (x < 0) { f[k] = -1; continue; }
            }
            y = x - k;
            while (x < N && y < M && P[x] == Q[y]) { x++; y++; }
            f[k] = x;
            if (odd && k >= delta - (d - 1) && k <= delta + (d - 1) && r[k] <= x) {
                *xm = x0 + x; *ym = y0 + x - k;
                return;
            }
        }
        lo = delta - d < -M ? -M : delta - d;
        hi = delta + d > N ? N : delta + d;
        if ((lo - delta - d) % 2 != 0) lo++;
        if ((hi - delta - d) % 2 != 0) hi--;
        for (k = lo; k <= hi; k += 2) {         /* backward, from (N, M) */
            if (d == 0) x = N;
            else {
                a = r[k + 1] <= N && r[k + 1] > 0 ? r[k + 1] - 1 : N + 1;              /* left */
                b = r[k - 1] <= N && r[k - 1] - (k - 1) > 0 ? r[k - 1] : N + 1;       /* up */
                x = a < b ? a : b;
                if (x > N) { r[k] = N + 1; continue; }
            }
            y = x - k;
            while (x > 0 && y > 0 && P[x - 1] == Q[y - 1]) { x--; y--; }
            r[k] = x;
            /* the forward path's end on this diagonal is no further from
             * the end than the backward path's point is: a split there
             * keeps the total */
            if (!odd && k >= -d && k <= d && f[k] >= 0 && x <= f[k]) {
                *xm = x0 + f[k]; *ym = y0 + f[k] - k;
                return;
            }
        }
        if (!o.minimal && d >= BOUND) {         /* too deep: the furthest point */
            long best = -1, bx = 0, by = 0;
            for (k = -d; k <= d; k++) {
                if (k >= -M && k <= N && f[k] >= 0 && 2 * f[k] - k > best) {
                    best = 2 * f[k] - k; bx = f[k]; by = f[k] - k;
                }
                if (delta + k >= -M && delta + k <= N && r[delta + k] <= N &&
                    N + M - (2 * r[delta + k] - (delta + k)) > best) {
                    best = N + M - (2 * r[delta + k] - (delta + k));
                    bx = r[delta + k]; by = r[delta + k] - (delta + k);
                }
            }
            *xm = x0 + bx; *ym = y0 + by;
            return;
        }
    }
    fprintf(stderr, "diff: internal error: no middle point\n");
    exit(2);
}

static void solve(long na, long nb)
{
    long cap = 64, n = 0, i;
    struct box *st = xmalloc(cap * sizeof *st), t;
    st[n].x0 = 0; st[n].x1 = na; st[n].y0 = 0; st[n].y1 = nb; n++;
    while (n > 0) {
        t = st[--n];
        while (t.x0 < t.x1 && t.y0 < t.y1 && A[t.x0] == B[t.y0]) { t.x0++; t.y0++; }
        while (t.x0 < t.x1 && t.y0 < t.y1 && A[t.x1 - 1] == B[t.y1 - 1]) { t.x1--; t.y1--; }
        if (t.x0 == t.x1 || t.y0 == t.y1) {
            for (i = t.x0; i < t.x1; i++) rdel[i] = 1;
            for (i = t.y0; i < t.y1; i++) rins[i] = 1;
            continue;
        }
        long xm, ym;
        split(t.x0, t.x1, t.y0, t.y1, &xm, &ym);
        if (n + 2 > cap) { cap *= 2; st = xrealloc(st, cap * sizeof *st); }
        st[n].x0 = xm; st[n].x1 = t.x1; st[n].y0 = ym; st[n].y1 = t.y1; n++;
        st[n].x0 = t.x0; st[n].x1 = xm; st[n].y0 = t.y0; st[n].y1 = ym; n++;
    }
    free(st);
}

void lcs(struct file *f1, struct file *f2, char *del, char *ins)
{
    long ncls = f1->n + f2->n + 1, i, na = 0, nb = 0;
    char *in1 = xmalloc(ncls), *in2 = xmalloc(ncls);
    long *ia = xmalloc((f1->n + 1) * sizeof *ia), *ib = xmalloc((f2->n + 1) * sizeof *ib);
    for (i = 0; i < ncls; i++) in1[i] = in2[i] = 0;
    for (i = 0; i < f1->n; i++) in1[f1->ln[i].cls] = 1;
    for (i = 0; i < f2->n; i++) in2[f2->ln[i].cls] = 1;
    A = xmalloc((f1->n + 1) * sizeof *A);
    B = xmalloc((f2->n + 1) * sizeof *B);
    for (i = 0; i < f1->n; i++) {
        del[i] = !in2[f1->ln[i].cls];
        if (!del[i]) { ia[na] = i; A[na++] = f1->ln[i].cls; }
    }
    for (i = 0; i < f2->n; i++) {
        ins[i] = !in1[f2->ln[i].cls];
        if (!ins[i]) { ib[nb] = i; B[nb++] = f2->ln[i].cls; }
    }
    fv = xmalloc((na + nb + 3) * sizeof *fv);
    bv = xmalloc((na + nb + 3) * sizeof *bv);
    rdel = xmalloc(na + 1);
    rins = xmalloc(nb + 1);
    for (i = 0; i < na; i++) rdel[i] = 0;
    for (i = 0; i < nb; i++) rins[i] = 0;
    solve(na, nb);
    for (i = 0; i < na; i++) if (rdel[i]) del[ia[i]] = 1;
    for (i = 0; i < nb; i++) if (rins[i]) ins[ib[i]] = 1;
    free(in1); free(in2); free(ia); free(ib);
    free(A); free(B); free(fv); free(bv); free(rdel); free(rins);
}
