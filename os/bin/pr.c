/* pr - print files in pages, as POSIX says:
 *
 *   pr [+PAGE] [-COLUMN] [-adFmprt] [-e[CHAR][GAP]] [-h HEADER]
 *      [-i[CHAR][GAP]] [-l LINES] [-n[CHAR][WIDTH]] [-o OFFSET]
 *      [-s[CHAR]] [-w WIDTH] [FILE...]
 *
 * A page is LINES lines (66): a header of five (two blank, "DATE FILE
 * Page N", two blank), the text, and five blank ones; -t leaves header
 * and trailer out (and so does a page too short for them), -F ends a
 * page with a form feed. -COLUMN sets the text in that many columns,
 * filled down (-a: across), the last page's balanced; -m puts each
 * file in a column of its own. Columns are WIDTH (72) wide in all,
 * a column's text cut to fit; -s separates them by CHAR (a tab) with
 * no padding. -d double-spaces, -e expands input tabs, -i turns output
 * spaces into tabs, -n numbers lines, -o indents every line, +PAGE
 * starts at that page, -p waits for a newline on /dev/tty before each
 * page when the output is a terminal, -r does not report files that
 * cannot be opened. The date is the file's modification time (now for
 * standard input), as "%b %e %H:%M %Y". Widths are in characters: a
 * char on trivm, a UTF-8 sequence on binary machines. A number in an
 * option (a width, a gap, a count of columns or lines, an offset)
 * above NMAX is refused: the buffers are sized from them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <limits.h>

#define NMAX 100000

static int columns = 1, across, dbl, formfeed, merge, pause_, quiet, notitle;
static int firstpage = 1, length = 66, width = 72, offset, wset;
static int etab, egap = 8, itab, igap = 8, ntab, nwidth, sepchar;
static char *header;
static int status;

static void usage(void);

struct in { FILE *f; char *name; time_t mtime; };

/* the columns a char takes: none for a UTF-8 continuation byte (a char
 * is a whole code point on trivm) */
static int cw(int c)
{
#ifdef __trivm__
    (void)c;
    return 1;
#else
    return (c & 0xC0) != 0x80;
#endif
}

static void nomem(void)
{
    fprintf(stderr, "pr: out of memory\n");
    exit(1);
}

/* -e[CHAR][GAP], -i, -n: the letter's optional character and number */
static void charnum(char *s, int *c, int *n, int defc, int defn)
{
    long v = defn;
    char *e;
    *c = defc;
    if (*s && (*s < '0' || *s > '9')) *c = *s++;
    if (*s) {
        v = strtol(s, &e, 10);
        if (*e || v > NMAX) usage();
        if (v <= 0) v = defn;
    }
    *n = (int)v;
}

/* the next line, without its newline, tabs expanded under -e (and in
 * columns); 0 at the end */
static char *readline(struct in *in)
{
    static char *buf, *out;
    static size_t cap, ocap;
    long n, i, col = 0, k = 0, tabs = 0;
    int t = etab ? etab : '\t', g = etab ? egap : 8;
    if (!in->f || (n = getline(&buf, &cap, in->f)) <= 0) return 0;
    if (buf[n - 1] == '\n') buf[--n] = 0;
    if (!etab && columns == 1 && !merge) return buf;
    for (i = 0; i < n; i++) tabs += buf[i] == t;
    if (tabs && g > (SSIZE_MAX - n - 1) / tabs) nomem();     /* a tab gives at most g spaces */
    if (ocap < (size_t)(n + tabs * g + 1)) {
        char *o = realloc(out, n + tabs * g + 1);
        if (!o) nomem();
        out = o;
        ocap = n + tabs * g + 1;
    }
    for (i = 0; i < n; i++) {
        if (buf[i] == t) do out[k++] = ' '; while (++col % g);
        else { out[k++] = buf[i]; col += cw(buf[i]); }
    }
    out[k] = 0;
    return out;
}

static void put(char *s)
{
    fputs(s, stdout);
}

/* a whole output line: the offset, then s with -i's tabs */
static void emit(char *s)
{
    long col = 0, sp = 0;
    int i;
    for (i = 0; i < offset; i++) putchar(' ');
    for (; *s; s++) {
        if (itab && *s == ' ') {
            sp++;
            if ((col + sp) % igap == 0) { putchar(sp > 1 ? itab : ' '); col += sp; sp = 0; }
            continue;
        }
        while (sp) { putchar(' '); sp--; col++; }
        putchar(*s);
        col += cw(*s);
    }
    putchar('\n');
}

/* a line's number under -n: WIDTH digits (the last ones) and CHAR */
static int numfield(char *buf, long num)
{
    long m = 1;
    int i, k;
    for (i = 0; i < nwidth && m < 100000000; i++) m *= 10;
    k = sprintf(buf, "%*ld", nwidth, num % m);
    buf[k++] = ntab;
    buf[k] = 0;
    return k;
}

/* one column's text: its number (numbered), cut to w characters (all
 * of it when w < 0); *vis gets its width */
static char *cell(char *buf, char *text, long num, int numbered, int w, int *vis)
{
    int k = numbered ? numfield(buf, num) : 0, v = k;
    if (k && w >= 0 && buf[k - 1] == '\t') buf[k - 1] = ' ';   /* a tab would break the columns */
    if (w < 0) w = 1 << 20;
    while (*text && (v < w || !cw(*text))) { v += cw(*text); buf[k++] = *text++; }
    buf[k] = 0;
    *vis = v;
    return buf;
}

static void title(struct in *in, int page)
{
    char date[64];
    time_t t = in ? in->mtime : time(0);
    struct tm *tm = localtime(&t);
    if (!tm || !strftime(date, sizeof date, "%b %e %H:%M %Y", tm)) strcpy(date, "?");
    putchar('\n');
    putchar('\n');
    for (int i = 0; i < offset; i++) putchar(' ');
    printf("%s %s Page %d\n\n\n", date, header ? header : in && in->name ? in->name : "", page);
}

static void waitkey(void)
{
    static FILE *tty;
    int c;
    if (!pause_ || !isatty(1)) return;
    if (!tty && !(tty = fopen("/dev/tty", "r"))) return;
    fflush(stdout);
    write(2, "\a", 1);
    while ((c = getc(tty)) != EOF && c != '\n') ;
}

/* print pages from the inputs: one (columns filled from it) or, under
 * -m, one per column */
static void pages(struct in *ins, int nin)
{
    int k = merge ? nin : columns, body = notitle ? length : length - 10;
    int rows = dbl ? (body + 1) / 2 : body, page = 1, i, r, c;
    int colw = merge || k > 1 ? (width - (k - 1)) / k : -1;
    long num = 0;
    size_t cap = 0, need;
    char **text, *line = 0, *out = 0;
    long *nums;
    if (rows < 1) rows = 1;
    text = calloc((size_t)k * rows, sizeof *text);
    nums = calloc((size_t)k * rows, sizeof *nums);
    if (!text || !nums) nomem();
    for (;; page++) {
        int n = 0, used;
        if (merge) {                        /* row r: line r of each file */
            int any = 0;
            for (r = 0; r < rows; r++) {
                int got = 0;
                for (c = 0; c < k; c++) {
                    char *s = readline(&ins[c]);
                    text[r * k + c] = s ? strdup(s) : 0;
                    got |= s != 0;
                }
                if (!got) break;
                nums[r] = ++num;
                any = 1;
                n++;
            }
            if (!any) break;
            used = n;
        } else {
            char *s;
            while (n < rows * k && (s = readline(&ins[0]))) {
                text[n] = strdup(s);
                nums[n++] = ++num;
            }
            if (!n) break;
            used = n < rows * k ? (n + k - 1) / k : rows;   /* the last page: balanced */
        }
        if (page >= firstpage) {
            waitkey();
            if (!notitle) title(merge ? 0 : &ins[0], page);
            for (r = 0; r < used; r++) {
                int at = 0, base, vis = 0, cv;
                /* room for the row: each column's text, its number (-n:
                 * nwidth digits and a char; -m one for the row), its
                 * padding to colw and a separator */
                for (need = 64 + (ntab ? nwidth + 2 : 0), c = 0; c < k; c++) {
                    int idx = merge || across ? r * k + c : c * used + r;
                    need += (idx < k * rows && text[idx] ? strlen(text[idx]) : 0) + 32 + (colw > 0 ? colw : 0) +
                            (ntab ? nwidth + 2 : 0);
                }
                if (need > cap) {
                    cap = need;
                    if (!(line = realloc(line, cap)) || !(out = realloc(out, cap))) nomem();
                }
                out[0] = 0;
                if (merge && ntab) vis = at = numfield(out, nums[r]);   /* -m: the row's number, once */
                base = vis;
                for (c = 0; c < k; c++) {
                    int idx = merge || across ? r * k + c : c * used + r;
                    char *t;
                    if (!merge && idx >= n) continue;
                    t = text[idx] ? text[idx] : "";
                    at += sprintf(out + at, "%s", cell(line, t, nums[idx], ntab && !merge, colw, &cv));
                    vis += cv;
                    if (c < k - 1) {
                        if (sepchar) out[at++] = sepchar, vis++;
                        else while (vis < base + (c + 1) * (colw + 1)) out[at++] = ' ', vis++;
                        out[at] = 0;
                    }
                }
                while (at > 0 && out[at - 1] == ' ' && !sepchar) out[--at] = 0;
                emit(out);
                if (dbl) putchar('\n');
            }
            if (formfeed) putchar('\f');           /* every page, with -t too */
            else if (!notitle) for (r = (dbl ? 2 * used : used); r < body + 5; r++) putchar('\n');
        }
        for (i = 0; i < k * rows; i++) { free(text[i]); text[i] = 0; }
    }
    free(text); free(nums); free(line); free(out);
}

static int open_in(struct in *in, char *name)
{
    struct stat st;
    in->name = name;
    in->mtime = time(0);
    if (!strcmp(name, "-")) { in->f = stdin; in->name = ""; return 0; }
    if (!(in->f = fopen(name, "r"))) {
        if (!quiet) fprintf(stderr, "pr: %s: cannot open\n", name);
        status = 1;
        return -1;
    }
    if (fstat(fileno(in->f), &st) == 0) in->mtime = st.st_mtime;
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: pr [+page] [-column] [-adFmprt] [-e[char][gap]] [-h header] [-i[char][gap]]\n"
                    "          [-l lines] [-n[char][width]] [-o offset] [-s[char]] [-w width] [file...]\n");
    exit(2);
}

static int number(char *s, long max)
{
    char *e;
    long n = strtol(s, &e, 10);
    if (!*s || *e || n < 0 || n > max) usage();
    return (int)n;
}

int main(int argc, char **argv)
{
    int i, nf = 0;
    char **files = calloc(argc + 1, sizeof *files);
    for (i = 1; i < argc; i++) {           /* options may follow files too */
        char *a = argv[i];
        if (a[0] == '+' && a[1]) { firstpage = number(a + 1, INT_MAX); continue; }
        if (a[0] != '-' || !a[1]) { files[nf++] = a; continue; }
        if (!strcmp(a, "--")) { while (++i < argc) files[nf++] = argv[i]; break; }
        for (a++; *a; a++) {
            char *rest = a + 1, *val;
            if (*a >= '0' && *a <= '9') {   /* -COLUMN */
                for (columns = 0; a[0] >= '0' && a[0] <= '9'; a++)
                    if ((columns = columns * 10 + a[0] - '0') > NMAX) usage();
                a--;
                continue;
            }
            switch (*a) {
            case 'a': across = 1; break;
            case 'd': dbl = 1; break;
            case 'F': case 'f': formfeed = 1; break;
            case 'm': merge = 1; break;
            case 'p': pause_ = 1; break;
            case 'r': quiet = 1; break;
            case 't': notitle = 1; break;
            case 'e': charnum(rest, &etab, &egap, '\t', 8); a += strlen(rest); break;
            case 'i': charnum(rest, &itab, &igap, '\t', 8); a += strlen(rest); break;
            case 'n': charnum(rest, &ntab, &nwidth, '\t', 5); a += strlen(rest); break;
            case 's': sepchar = *rest ? *rest : '\t'; a += strlen(rest); break;
            case 'h': case 'l': case 'o': case 'w':
                val = *rest ? rest : i + 1 < argc ? argv[++i] : 0;
                if (!val) usage();
                if (*a == 'h') header = val;
                else if (*a == 'l') length = number(val, NMAX);
                else if (*a == 'o') offset = number(val, NMAX);
                else { width = number(val, NMAX); wset = 1; }
                a += strlen(rest);
                break;
            default: usage();
            }
        }
    }
    if (columns < 1) columns = 1;
    if (sepchar && !wset) width = 512;
    if (length <= 10) notitle = 1;         /* no room for header and trailer */
    if (merge) {
        struct in *ins = calloc(nf ? nf : 1, sizeof *ins);
        int n = 0;
        for (i = 0; i < nf; i++) if (open_in(&ins[n], files[i]) == 0) n++;
        if (!nf) { open_in(&ins[0], "-"); n = 1; }
        if (n) pages(ins, n);
    } else {
        if (!nf) files[nf++] = "-";
        for (i = 0; i < nf; i++) {
            struct in in;
            if (open_in(&in, files[i]) < 0) continue;
            pages(&in, 1);
            if (in.f != stdin) fclose(in.f);
        }
    }
    fflush(stdout);
    return status;
}
