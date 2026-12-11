/* tywidgets.c - small terminal widgets; no writes until term.frame(). */
#include <tryton.h>
#include <string.h>

/* Text from tools and endpoints cannot inject terminal controls. One code
 * point is one column, including combining and wide characters by contract. */
static char *clean(char *s)
{
    char *r = ty_gcleaf(strlen(s) + 1);
    long k = 0;
    for (long i = 0; s[i]; i++) {
        long c = s[i];
#ifndef __trivm__
        c = (unsigned char)s[i];
#endif
        r[k++] = c < 32 || c == 127 ? ' ' : s[i];
    }
    r[k] = 0;
    return r;
}

char *ty_term_status(char *s, long width)
{
    if (width < 0) width = 0;
    char *r = ty_term_cut(clean(s), 0, width);
    long n = ty_term_columns(r);
    char *pad = ty_gcleaf(width - n + 1);
    memset(pad, ' ', width - n); pad[width - n] = 0;
    return ty_scat(r, pad);
}

/* Rows of one physical line, wrapped by words in code points (one
 * column each, as columns() counts), each with the line's style. A
 * break lands on the last space that fits and drops the spaces at
 * it; a word longer than the width is split at the width, so no
 * row is ever wider than width and nothing is cut off. */
static void wrap(TyList *rows, TyList *marks, char *text, char *style, long width)
{
    char *p = text;
    do {
        char *end = strchr(p, '\n');
        long n = end ? end - p : (long)strlen(p);
        char *line = ty_gcleaf(n + 1);
        memcpy(line, p, n); line[n] = 0;
        line = clean(line);
        if (!ty_term_columns(line)) { ty_lappend(rows, (long)""); ty_lappend(marks, (long)style); }
        char *rest = line;
        while (ty_term_columns(rest) > width) {
            char *head = ty_term_cut(rest, 0, width);
            long at = -1;
            for (long i = ty_term_columns(head) - 1; i > 0; i--)
                if (*ty_term_cut(head, i, 1) == ' ') { at = i; break; }
            if (at > 0) {
                ty_lappend(rows, (long)ty_term_cut(rest, 0, at));
                rest = ty_term_cut(rest, at + 1, ty_term_columns(rest));
                while (*rest == ' ')
                    rest = ty_term_cut(rest, 1, ty_term_columns(rest));
            } else {
                ty_lappend(rows, (long)head);
                rest = ty_term_cut(rest, width, ty_term_columns(rest));
                if (*rest == ' ')
                    while (*rest == ' ')
                        rest = ty_term_cut(rest, 1, ty_term_columns(rest));
            }
            ty_lappend(marks, (long)style);
        }
        if (*rest) {
            ty_lappend(rows, (long)rest);
            ty_lappend(marks, (long)style);
        }
        if (!end) break;
        p = end + 1;
    } while (*p);
}

static char *render(TyList *rows, TyList *marks, long width, long height, long offset)
{
    if (offset < 0) offset = 0;
    long top = rows->len - height - offset;
    if (top < 0) top = 0;
    char *out = "";
    for (long y = 0; y < height; y++) {
        char *s = top + y < rows->len ? (char *)rows->v[top + y] : "";
        char *st = top + y < rows->len ? (char *)marks->v[top + y] : "";
        out = ty_scatn(6, out, ty_term_move(y, 0), st, ty_term_status(s, width), *st ? "\033[0m" : "", "\033[K");
    }
    return out;
}

char *ty_term_view(char *text, long width, long height, long offset)
{
    if (width < 1 || height < 1) return "";
    TyList *rows = ty_lit(0), *marks = ty_lit(0);
    wrap(rows, marks, text, "", width);
    return render(rows, marks, width, height, offset);
}

/* view for a list of lines, line i drawn in styles[i] (a style() string, or
 * empty for the default); the styles are the caller's, the lines are cleaned. */
char *ty_term_paint(TyList *lines, TyList *styles, long width, long height, long offset)
{
    if (width < 1 || height < 1) return "";
    TyList *rows = ty_lit(0), *marks = ty_lit(0);
    /* only the tail that can show: from the end, lines until height +
     * offset rows (a line without a newline takes ceil(columns / width)
     * rows, at least one), so a long transcript costs what is visible */
    long first = lines->len, need = height + (offset > 0 ? offset : 0), have = 0;
    while (first > 0 && have < need) {
        char *l = (char *)lines->v[first - 1];
        if (strchr(l, '\n')) break;             /* wrap() counts those: take the rest whole */
        long cols = ty_term_columns(l);
        have += cols ? (cols + width - 1) / width : 1;
        first--;
    }
    if (have < need) first = 0;
    for (long i = first; i < lines->len; i++)
        wrap(rows, marks, (char *)lines->v[i], i < styles->len ? (char *)styles->v[i] : "", width);
    return render(rows, marks, width, height, offset);
}

#define HISTMAX 1000

static char *line = "", *draft = "";
static long pos, histpos;
static int pasting;                     /* between PASTE and PASTE-END: Enter is a newline */

int ty_term_pasting(void) { return pasting; }
static TyList *history;

static void histadd(char *s)
{
    if (!*s || *s == ' ') return;
    if (history->len && !strcmp(s, (char *)history->v[history->len - 1])) return;
    if (history->len == HISTMAX) ty_lpop(history, 0, 1);
    ty_lappend(history, (long)s);
}

char *ty_term_text(void) { return line; }

TyList *ty_term_history(void)
{
    if (!history) history = ty_lit(0);
    TyList *r = ty_lit(0);
    for (long i = 0; i < history->len; i++)
        ty_lappend(r, history->v[i]);
    return r;
}

void ty_term_sethistory(TyList *lines)
{
    if (!history) history = ty_lit(0);
    while (history->len) ty_lpop(history, history->len - 1, 1);
    for (long i = 0; i < lines->len; i++)
        histadd((char *)lines->v[i]);
    line = draft = "";
    pos = 0;
    histpos = history->len;
}

char *ty_term_line(char *key)
{
    if (!history) history = ty_lit(0);
    long n = ty_term_columns(line);
    if (!strcmp(key, "PASTE")) { pasting = 1; return ""; }
    if (!strcmp(key, "PASTE-END")) { pasting = 0; return ""; }
    /* a newline in the text: pasted, or typed with Alt-Enter; a pasted
     * tab stays a tab */
    if ((pasting && (!strcmp(key, "ENTER") || !strcmp(key, "TAB"))) || !strcmp(key, "ALT-ENTER")) {
        char *c = !strcmp(key, "TAB") ? "\t" : "\n";
        line = ty_scatn(3, ty_term_cut(line, 0, pos), c, ty_term_cut(line, pos, n)); pos++;
        return "";
    }
    if (!strcmp(key, "ENTER")) {
        histadd(line);
        histpos = history->len;
        return "submit";
    }
    if (!strcmp(key, "EOF") || !strcmp(key, "CTRL-D")) return "eof";
    if (!strcmp(key, "CTRL-C") || !strcmp(key, "RESET")) {
        line = draft = ""; pos = 0; histpos = history->len; pasting = 0;
        return !strcmp(key, "CTRL-C") ? "cancel" : "";
    }
    if (!strcmp(key, "UP")) {
        if (histpos == history->len) draft = line;
        if (histpos > 0) line = (char *)history->v[--histpos];
        pos = ty_term_columns(line);
    } else if (!strcmp(key, "DOWN")) {
        if (histpos < history->len) histpos++;
        line = histpos == history->len ? draft : (char *)history->v[histpos];
        pos = ty_term_columns(line);
    } else if (!strcmp(key, "LEFT")) { if (pos > 0) pos--; }
    else if (!strcmp(key, "RIGHT")) { if (pos < n) pos++; }
    else if (!strcmp(key, "HOME") || !strcmp(key, "CTRL-A")) pos = 0;
    else if (!strcmp(key, "END") || !strcmp(key, "CTRL-E")) pos = n;
    else if (!strcmp(key, "CTRL-U")) { line = ty_term_cut(line, pos, n); pos = 0; }
    else if (!strcmp(key, "CTRL-K")) line = ty_term_cut(line, 0, pos);
    else if (!strcmp(key, "BACKSPACE")) {
        if (pos > 0) { line = ty_scat(ty_term_cut(line, 0, pos - 1), ty_term_cut(line, pos, n)); pos--; }
    } else if (!strcmp(key, "DELETE")) line = ty_scat(ty_term_cut(line, 0, pos), ty_term_cut(line, pos + 1, n));
    else if (ty_term_columns(key) == 1 && (unsigned char)*key >= 32 && *key != 127) {
        line = ty_scatn(3, ty_term_cut(line, 0, pos), key, ty_term_cut(line, pos, n)); pos++;
    }
    return "";
}

/* the line as shown: a newline is a mark of one column, a tab a space */
static char *shown(char *s)
{
#ifdef __trivm__
    char *mark = "|";
#else
    char *mark = "\342\206\265";             /* U+21B5, a down-left arrow */
#endif
    long m = strlen(mark), k = 0;
    char *r = ty_gcleaf(strlen(s) * m + 1);
    for (long i = 0; s[i]; i++) {
        if (s[i] == '\n') { memcpy(r + k, mark, m); k += m; }
        else r[k++] = s[i];
    }
    r[k] = 0;
    return clean(r);
}

char *ty_term_editor(long width)
{
    if (width < 1) return "";
    long start = pos >= width ? pos - width + 1 : 0;
    char *s = shown(line);
    char *a = ty_term_cut(s, start, pos - start);
    char *c = ty_term_cut(s, pos, 1);
    return ty_scatn(6, a, "\033[7m", *c ? c : " ", "\033[0m",
        ty_term_cut(s, pos + 1, width - (pos - start) - 1), "\033[K");
}

char *ty_term_answer(char *key)
{
    if (!strcmp(key, "y") || !strcmp(key, "Y")) return "y";
    if (!strcmp(key, "a") || !strcmp(key, "A")) return "a";
    if (!strcmp(key, "n") || !strcmp(key, "N") || !strcmp(key, "ESCAPE") ||
        !strcmp(key, "CTRL-C") || !strcmp(key, "CTRL-D") || !strcmp(key, "EOF")) return "n";
    return "";
}
