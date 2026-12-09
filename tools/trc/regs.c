/* regs.c - local variables in registers.
 *
 * Before a function body is compiled its tokens are read ahead
 * (slurp_block) and scanned by name: how often each name is used,
 * weighted by loop nesting, and whether `&` is ever applied to it. A
 * local or parameter of word type (int, pointer, enum) whose name is
 * never address-taken and that scores high enough gets a callee-saved
 * register as its home, and the code generator uses the register in
 * place of the frame slot.
 *
 * The registers, and which types may live in one, are the back end's
 * (be_nregs, be_regnum, be_reg_ok; on trivm the callee-saved r9..r14
 * and r16..r23, docs/TOOLCHAIN.md). The back end's prologue saves the
 * ones a function uses and the epilogue restores them.
 *
 * The scan is conservative, never wrong: shadowed names share a score,
 * an `&` anywhere disqualifies every variable of that name, and a
 * function that mentions setjmp, vfork or volatile keeps all its
 * variables in memory. If the address of any parameter is taken (as
 * va_start does) no parameter gets a register.
 */
#include "trc.h"

#define MAXREGS 256                    /* be_nregs() is at most this (an IR back end has many) */
#define HSIZE 1021
#define THRESH (be_nregs() > 32 ? 1 : 4)   /* minimum weighted uses; an IR's virtual
                                         * registers take every eligible variable */

static char *hname[HSIZE];
static long hscore[HSIZE];
static char htaken[HSIZE];
static int hgen[HSIZE], gen;          /* an entry is live when hgen == gen */
static char hdecl[HSIZE];             /* declared in the body (looks like it) */
static long cutoff;                   /* the score a variable needs for a register */
static int disabled;                   /* nothing in registers in this function */
static int nused;                      /* registers held by live scopes */
static int usedmask[MAXREGS];          /* registers the function touched */

static int find(char *name, int add)
{
    long h = ((long)name / 8) % HSIZE;
    if (h < 0) h = -h;
    for (int probes = 0; probes < HSIZE; probes++) {
        if (hgen[h] != gen) {
            if (!add) return -1;
            hgen[h] = gen;
            hname[h] = name;
            hscore[h] = 0;
            htaken[h] = 0;
            hdecl[h] = 0;
            return (int)h;
        }
        if (hname[h] == name) return (int)h;
        h = h + 1 == HSIZE ? 0 : h + 1;
    }
    disabled = 1;                      /* table full: give up on this function */
    return -1;
}

static int punct(struct tok *t, char *s) { return t->kind == T_PUNCT && !strcmp(t->s, s); }
static int ident(struct tok *t, char *s) { return t->kind == T_ID && !strcmp(t->s, s); }

/* the cutoff: the NREGS-th highest score among declared names that
 * can have a register (THRESH when there are fewer) */
static void set_cutoff(void)
{
    long top[MAXREGS];
    int nt = 0, nregs = be_nregs();
    for (int h = 0; h < HSIZE; h++) {
        if (hgen[h] != gen || !hdecl[h] || htaken[h] || hscore[h] < THRESH) continue;
        long sc = hscore[h];
        int j;
        if (nt < nregs) j = nt++;
        else if (sc <= top[nregs - 1]) continue;
        else j = nregs - 1;
        while (j > 0 && top[j - 1] < sc) { top[j] = top[j - 1]; j--; }
        top[j] = sc;
    }
    cutoff = nt == nregs ? top[nregs - 1] : THRESH;
}

/* a token that can end a declaration's type: a type keyword or a
 * typedef name ("int x", "UInt32 y", "struct s *p" via '*') */
static int typeish(struct tok *t)
{
    static char *kw[] = { "int", "char", "long", "short", "unsigned", "signed", "float",
                          "double", "__uint8", "__uint16", "_Bool", 0 };
    if (t->kind != T_ID) return 0;
    for (int i = 0; kw[i]; i++) if (!strcmp(t->s, kw[i])) return 1;
    struct sym *s = find_sym(t->s);
    return s && s->kind == S_TYPEDEF;
}

/* scan the body that starts at tok (a "{") */
void regs_prescan(void)
{
    long n, i, k;
    struct tok *list = slurp_block(&n);
    struct tok **v = malloc(n * sizeof(struct tok *));
    long *match = malloc(n * sizeof(long)), *diff = xalloc((n + 1) * sizeof(long));
    long *stack = malloc(n * sizeof(long)), sp = 0;
    if (!v || !match || !stack) fatal("out of memory", 0);
    i = 0;
    for (struct tok *t = list; t && i < n; t = t->next) v[i++] = t;
    n = i;
    gen++;
    for (i = 0; i < MAXREGS; i++) usedmask[i] = 0;
    disabled = 0;
    nused = 0;
    for (i = 0; i < n; i++) {          /* matching brackets */
        match[i] = -1;
        if (punct(v[i], "(") || punct(v[i], "{")) stack[sp++] = i;
        else if ((punct(v[i], ")") || punct(v[i], "}")) && sp > 0) {
            k = stack[--sp];
            match[k] = i;
            match[i] = k;
        }
    }
    for (i = 0; i < n; i++) {          /* loop regions add one nesting level */
        long end = -1;
        if ((ident(v[i], "for") || ident(v[i], "while")) && i + 1 < n && match[i + 1] > i) {
            k = match[i + 1] + 1;
            if (k < n && punct(v[k], "{") && match[k] > k) end = match[k];
            else {
                while (k < n && !punct(v[k], ";") && !punct(v[k], "}")) {
                    if (match[k] > k) k = match[k];
                    k++;
                }
                end = k < n ? k : n - 1;
            }
        } else if (ident(v[i], "do") && i + 1 < n && punct(v[i + 1], "{") && match[i + 1] > i)
            end = match[i + 1];
        if (end >= i) { diff[i]++; diff[end + 1]--; }
    }
    long depth = 0;
    for (i = 0; i < n; i++) {
        depth += diff[i];
        struct tok *t = v[i];
        if (t->kind == T_ID) {
            if (!strcmp(t->s, "setjmp") || !strcmp(t->s, "sigsetjmp") || !strcmp(t->s, "_setjmp") ||
                !strcmp(t->s, "vfork") || !strcmp(t->s, "volatile")) disabled = 1;
            if (i > 0 && (punct(v[i - 1], ".") || punct(v[i - 1], "->"))) continue;  /* member */
            int h = find(t->s, 1);
            if (h < 0) continue;
            if (i > 0 && (typeish(v[i - 1]) || (punct(v[i - 1], "*") && i > 1 &&
                                                (typeish(v[i - 2]) || punct(v[i - 2], "*")))))
                hdecl[h] = 1;
            long w = depth == 0 ? 1 : depth == 1 ? 8 : depth == 2 ? 64 : 256;
            if (hscore[h] < 100000000) hscore[h] += w;
            continue;
        }
        if (punct(t, "&")) {             /* & name, &(name): its address escapes */
            int paren = 0;
            k = i + 1;
            while (k < n && punct(v[k], "(")) { k++; paren = 1; }
            if (k < n && v[k]->kind == T_ID) {
                struct tok *after = k + 1 < n ? v[k + 1] : 0;
                /* &x, &(x): x's address; &x->m, &(s->m), &a[i]: not x's */
                (void)paren;
                if (!after || !(punct(after, "->") || punct(after, ".") || punct(after, "["))) {
                    int h = find(v[k]->s, 1);
                    if (h >= 0) htaken[h] = 1;
                }
            }
        }
    }
    free(v);
    free(match);
    free(diff);
    free(stack);
    /* the best NREGS declared names get registers: the cutoff is the
     * NREGS-th highest score (registers are handed out by declaration,
     * so without it the first ones declared would take them all) */
    set_cutoff();
}

/* parameters are declared before the body: count them as declared */
void regs_param(char *name)
{
    int h = find(name, 0);
    if (h >= 0 && !hdecl[h]) {
        hdecl[h] = 1;
        if (!htaken[h] && hscore[h] >= THRESH) set_cutoff();
    }
}

int regs_taken(char *name)
{
    int h = find(name, 0);
    return h >= 0 && htaken[h];
}

/* give s a register home if it qualifies */
void regs_assign(struct sym *s)
{
    if (disabled || nused >= be_nregs() || s->kind != S_LOCAL || !be_reg_ok(s->ty)) return;
    int h = find(s->name, 0);
    if (h < 0 || htaken[h] || hscore[h] < THRESH || hscore[h] < cutoff) return;
    usedmask[nused] = 1;
    s->reg = be_regnum(nused++);
}

/* registers are handed out like a stack: a scope gives back its own */
/* nothing of this function may live in a register (setjmp, vfork, volatile, a full table) */
int regs_off(void) { return disabled; }

int regs_mark(void) { return nused; }
void regs_release(int mark) { if (mark < nused) nused = mark; }

/* the callee-saved registers the function used, in a fixed order */
int regs_saved(int *list)
{
    int k = 0;
    for (int i = 0; i < be_nregs(); i++) if (usedmask[i]) list[k++] = be_regnum(i);
    return k;
}
