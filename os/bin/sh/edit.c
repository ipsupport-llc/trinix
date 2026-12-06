/* edit.c - interactive line editing for sh: cursor keys, history,
 * Tab completion of commands, paths and $variables, and PS1.
 *
 * The terminal is switched to raw mode (no ICANON/ECHO/ISIG) only
 * while a line is being edited; commands run in the cooked mode the
 * shell found at start-up, which also repairs the terminal after a
 * program that left it raw. History lives in memory and in
 * ~/.sh_history.
 */
#include <limits.h>
#include "sh.h"
#include <termios.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <sys/stat.h>

#define HMAX 200

static struct termios sane;
static int have_sane;
static char *hist[HMAX];
static int nhist;
static char histfile[256];

/* ---- history ---- */

static void hist_add(char *s, int save)
{
    long n = (long)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == ' ')) n--;
    if (n == 0) return;
    char *c = xmalloc(n + 1);
    memcpy(c, s, n);
    c[n] = 0;
    if (nhist > 0 && !strcmp(hist[nhist - 1], c)) { free(c); return; }
    if (nhist == HMAX) {
        free(hist[0]);
        memmove(hist, hist + 1, (HMAX - 1) * sizeof(char *));
        nhist--;
    }
    hist[nhist++] = c;
    if (save && histfile[0]) {
        FILE *f = fopen(histfile, "a");
        if (f) { fprintf(f, "%s\n", c); fclose(f); }
    }
}

/* the shell's own terminal modes again (after a job stopped or was killed) */
void edit_tmodes(void)
{
    if (have_sane) tcsetattr(0, TCSADRAIN, &sane);
}

void edit_init(void)
{
    char line[1024];
    if (tcgetattr(0, &sane) == 0) have_sane = 1;
    char *home = get_var("HOME");
    if (!home) return;
    snprintf(histfile, sizeof histfile, "%s/.sh_history", home);
    FILE *f = fopen(histfile, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) hist_add(line, 0);
    fclose(f);
}

int hist_list(void)
{
    for (int i = 0; i < nhist; i++) printf("%5d  %s\n", i + 1, hist[i]);
    return 0;
}

int edit_history_number(void) { return nhist + 1; }

/* ---- the editor ---- */

struct ed {
    char *b;                 /* the line */
    long len, pos, cap;
    char *prompt;
    long plen;               /* visible width of the prompt's last line */
    int cols, rows;
    long dirty;              /* first changed byte, or -1 */
    long cursor, painted, top; /* screen columns from the start of the prompt */
};

static void wr(char *s) { write(2, s, strlen(s)); }

/* Characters: on trivm a char holds a whole code point; on a byte
 * machine (riscv64) text is UTF-8, and a character is a lead byte and
 * its continuation bytes (10xxxxxx). The cursor and the deletions move
 * by characters, the screen is measured in them (one column each). */
#ifdef __trivm__
#define CONT(c) 0
#else
#define CONT(c) (((unsigned char)(c) & 0xC0) == 0x80)
#endif

static long prevc(struct ed *e, long p)
{
    if (p > 0) p--;
    while (p > 0 && CONT(e->b[p])) p--;
    return p;
}

static long nextc(struct ed *e, long p)
{
    if (p < e->len) p++;
    while (p < e->len && CONT(e->b[p])) p++;
    return p;
}

static long cwidth(char *s, long n)          /* columns of n bytes */
{
    long w = 0;
    for (long i = 0; i < n; i++) if (!CONT(s[i])) w++;
    return w;
}

static void changed(struct ed *e, long from)
{
    if (e->dirty < 0 || from < e->dirty) e->dirty = from;
}

/* delete the bytes [a, b) of the line */
static void cut(struct ed *e, long a, long b)
{
    changed(e, a);
    memmove(e->b + a, e->b + b, e->len - b);
    e->len -= b - a;
    if (e->pos > b) e->pos -= b - a;
    else if (e->pos > a) e->pos = a;
}

static long visible_width(char *s)
{
    long w = 0;
    for (; *s; s++) {
        if (*s == '\n') { w = 0; continue; }
        if (*s == '\033') {                  /* skip an escape sequence */
            s++;
            if (*s == '[') { s++; while (*s && !(*s >= '@' && *s <= '~')) s++; }
            if (!*s) break;
            continue;
        }
        if (!CONT(*s)) w++;
    }
    return w;
}

static void motion(long n, char direction)
{
    char seq[32];
    if (n) {
        snprintf(seq, sizeof seq, "\033[%ld%c", n, direction);
        wr(seq);
    }
}

static void move_cursor(struct ed *e, long to)
{
    long dy = to / e->cols - e->cursor / e->cols;
    long dx = to % e->cols - e->cursor % e->cols;
    motion(dy < 0 ? -dy : dy, dy < 0 ? 'A' : 'B');
    motion(dx < 0 ? -dx : dx, dx < 0 ? 'D' : 'C');
    e->cursor = to;
}

static void draw_prompt(struct ed *e)
{
    wr("\r");
    wr(e->prompt);
    e->cursor = e->painted = e->plen;
    if (e->plen && e->plen % e->cols == 0) wr("\r\n");
    e->top = e->cursor / e->cols - e->rows + 1;
    if (e->top < 0) e->top = 0;
    e->dirty = 0;
}

static void refresh(struct ed *e)
{
    long to = e->plen + cwidth(e->b, e->pos);
    long from = e->dirty < 0 ? e->len : e->dirty;
    long at = e->plen + cwidth(e->b, from);
    long bottom = (e->top + e->rows) * e->cols;
    /* If the cursor moves out of view, show the rows around it. Appending
     * at the bottom uses the terminal's normal scroll instead. */
    if (to < e->top * e->cols || (to >= bottom && at != e->cursor)) {
        move_cursor(e, e->top * e->cols);
        wr("\033[J");
        e->top = to / e->cols;
        e->cursor = e->painted = e->top * e->cols;
        if (e->cursor <= e->plen) {
            draw_prompt(e);
        }
        at = e->cursor;
        from = 0;
        for (long col = e->plen; col < at && from < e->len; col++) from = nextc(e, from);
        changed(e, from);
        bottom = (e->top + e->rows) * e->cols;
    } else if (at < e->top * e->cols) {
        while (at < e->top * e->cols && from < e->len) { from = nextc(e, from); at++; }
    }

    if (e->dirty >= 0 && at < bottom && at >= e->top * e->cols) {
        move_cursor(e, at);
        while (from < e->len && (e->cursor + 1 < bottom || e->cursor < to)) {
            long end = from, room = e->cols - e->cursor % e->cols;
            if (to < bottom && e->cursor + room == bottom) room--;
            while (end < e->len && room > 0) {
                end = nextc(e, end);
                room--;
            }
            write(2, e->b + from, end - from);
            e->cursor += cwidth(e->b + from, end - from);
            if (e->cursor % e->cols == 0) wr("\r\n");
            from = end;
            if (e->cursor >= bottom) {
                e->top++;
                bottom += e->cols;
            }
        }
        if (e->cursor < e->painted) wr("\033[J");
        e->painted = e->cursor;
        e->dirty = -1;
    }
    if (to < e->top * e->cols) to = e->top * e->cols;
    move_cursor(e, to);
}

static void insert(struct ed *e, char *s, long n)
{
    if (e->len + n >= e->cap - 1) n = e->cap - 2 - e->len;
    if (n <= 0) return;
    changed(e, e->pos);
    memmove(e->b + e->pos + n, e->b + e->pos, e->len - e->pos);
    memcpy(e->b + e->pos, s, n);
    e->pos += n;
    e->len += n;
}

static void set_line(struct ed *e, char *s)
{
    long n = (long)strlen(s);
    if (n > e->cap - 2) n = e->cap - 2;
    changed(e, 0);
    memcpy(e->b, s, n);
    e->len = n;
    e->pos = n;
}

/* ---- completion ---- */

struct cands { char **v; int n, cap; };

static void cand_add(struct cands *c, char *s, int isdir)
{
    long n = (long)strlen(s);
    char *d = xmalloc(n + 2);
    strcpy(d, s);
    if (isdir) { d[n] = '/'; d[n + 1] = 0; }
    for (int i = 0; i < c->n; i++) if (!strcmp(c->v[i], d)) { free(d); return; }
    if (c->n == c->cap) {
        int nc = c->cap ? c->cap * 2 : 32;
        char **v = xmalloc(nc * sizeof(char *));
        if (c->n) memcpy(v, c->v, c->n * sizeof(char *));
        free(c->v);
        c->v = v;
        c->cap = nc;
    }
    c->v[c->n++] = d;
}

static int is_dir(char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_exec(char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && !S_ISDIR(st.st_mode) && access(path, X_OK) == 0;
}

/* entries of dir starting with prefix; dirs get a trailing '/' */
static void complete_dir(struct cands *c, char *dir, char *prefix, int only_exec)
{
    DIR *d = opendir(*dir ? dir : ".");
    struct dirent *de;
    char full[512];
    long pl = (long)strlen(prefix);
    if (!d) return;
    while ((de = readdir(d))) {
        char *nm = de->d_name;
        if (nm[0] == '.' && prefix[0] != '.') continue;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        if (strncmp(nm, prefix, pl)) continue;
        snprintf(full, sizeof full, "%s%s%s", *dir ? dir : ".", "/", nm);
        int dirp = is_dir(full);
        if (only_exec && !dirp && !is_exec(full)) continue;
        cand_add(c, nm, dirp);
    }
    closedir(d);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char **)a, *(char **)b); }

static void gather(struct cands *c, char *word, int first)
{
    long wl = (long)strlen(word);
    if (word[0] == '$') {                    /* variables */
        for (struct sh_var *v = sh_vars; v; v = v->next) {
            long k = strlen(v->name);
            if (k >= wl - 1 && !strncmp(v->name, word + 1, wl - 1)) {
                char nm[128];
                if (k > 120) continue;
                nm[0] = '$';
                memcpy(nm + 1, v->name, k);
                nm[k + 1] = 0;
                cand_add(c, nm, 0);
            }
        }
        return;
    }
    char *slash = strrchr(word, '/');
    if (first && !slash) {                   /* a command name */
        static char *kw[] = { "if", "then", "else", "elif", "fi", "for", "while", "until",
            "do", "done", "case", "esac", "history", 0 };
        char *path = get_var("PATH") ? get_var("PATH") : "/bin";
        char dir[PATH_MAX];
        for (int i = 0; kw[i]; i++) if (!strncmp(kw[i], word, wl)) cand_add(c, kw[i], 0);
        static char *bi[] = { ":", "true", "false", "cd", "pwd", "exit", "export", "unset", "set",
            "shift", "read", "readonly", "test", "echo", "printf", "source", "eval", "exec", "wait", "type", "alias", "unalias", "command",
            "help", "break", "continue", "return", "history", "umask", 0 };
        for (int i = 0; bi[i]; i++) if (!strncmp(bi[i], word, wl)) cand_add(c, bi[i], 0);
        while (*path) {
            long n = (long)strcspn(path, ":");
            if (n > 0 && n < 255) {
                memcpy(dir, path, n);
                dir[n] = 0;
                struct cands t;
                memset(&t, 0, sizeof t);
                complete_dir(&t, dir, word, 1);
                for (int i = 0; i < t.n; i++) {
                    long l = (long)strlen(t.v[i]);
                    if (t.v[i][l - 1] != '/') cand_add(c, t.v[i], 0);
                    free(t.v[i]);
                }
                free(t.v);
            }
            path += n;
            if (*path == ':') path++;
        }
        return;
    }
    /* a path: list the directory part, match the rest */
    char dir[300], shown[300];
    long dl = slash ? slash - word + 1 : 0;
    memcpy(shown, word, dl);
    shown[dl] = 0;
    if (word[0] == '~' && get_var("HOME") && (word[1] == '/' || word[1] == 0) && slash)
        snprintf(dir, sizeof dir, "%s%s", get_var("HOME"), shown + 1);
    else strcpy(dir, shown);
    if (dl > 1) dir[strlen(dir) - 1] = 0;     /* "a/b/" -> "a/b" ("/" stays) */
    complete_dir(c, dir, word + dl, 0);
}

/* longest common prefix of all candidates */
static long lcp(struct cands *c)
{
    long n = (long)strlen(c->v[0]);
    for (int i = 1; i < c->n; i++) {
        long k = 0;
        while (k < n && c->v[i][k] == c->v[0][k]) k++;
        n = k;
    }
    return n;
}

static void show_cands(struct ed *e, struct cands *c)
{
    long w = 0;
    for (int i = 0; i < c->n; i++) if ((long)strlen(c->v[i]) > w) w = (long)strlen(c->v[i]);
    w += 2;
    long per = e->cols / w;
    if (per < 1) per = 1;
    move_cursor(e, e->painted);
    wr("\r\n");
    for (int i = 0; i < c->n; i++) {
        wr(c->v[i]);
        if ((i + 1) % per == 0 || i == c->n - 1) wr("\r\n");
        else for (long k = (long)strlen(c->v[i]); k < w; k++) wr(" ");
    }
    draw_prompt(e);
}

static int complete(struct ed *e, int again)
{
    long s = e->pos;
    while (s > 0 && !strchr(" \t;|&<>()`", e->b[s - 1])) s--;
    long t = s;
    while (t > 0 && (e->b[t - 1] == ' ' || e->b[t - 1] == '\t')) t--;
    int first = t == 0 || strchr(";|&(`", e->b[t - 1]) != 0;
    char word[300];
    long wl = e->pos - s;
    if (wl > 290) return 0;
    memcpy(word, e->b + s, wl);
    word[wl] = 0;
    struct cands c;
    memset(&c, 0, sizeof c);
    gather(&c, word, first);
    if (c.n == 0) { wr("\a"); return 0; }
    qsort(c.v, c.n, sizeof(char *), cmp_str);
    long base = word[0] == '$' ? 0 : (strrchr(word, '/') ? strrchr(word, '/') - word + 1 : 0);
    long have = wl - base, common = lcp(&c);
    int progressed = 0;
    if (common > have) {                     /* insert what all candidates share */
        char *add = c.v[0] + have;
        for (long i = 0; i < common - have; i++) {
            if (add[i] == ' ' || add[i] == '\'' || add[i] == '"') insert(e, "\\", 1);
            insert(e, add + i, 1);
        }
        progressed = 1;
    }
    if (c.n == 1) {
        long l = (long)strlen(c.v[0]);
        if (c.v[0][l - 1] != '/') insert(e, " ", 1);
    } else if (!progressed) {
        if (again) show_cands(e, &c);
        else wr("\a");
    }
    for (int i = 0; i < c.n; i++) free(c.v[i]);
    free(c.v);
    return progressed || c.n == 1;
}

static int rdc(void)
{
    char ch;
    long n = read(0, &ch, 1);
    for (int i = 0; n < 0 && i < 3 && jobs_retake(); i++) n = read(0, &ch, 1);   /* a job took the terminal */
    if (n <= 0) return -1;
    return (unsigned char)ch;
}

/* read one line with editing into buf (with the '\n'); returns its
 * length, 0 at end of input */
long edit_line(char *prompt, char *buf, long cap)
{
    struct termios raw;
    struct winsize ws;
    struct ed e;
    int hidx = nhist, tabs = 0;
    char saved[2048];
    saved[0] = 0;
    if (!have_sane) {
        wr(prompt);
        return fgets(buf, (int)cap, stdin) ? (long)strlen(buf) : 0;
    }
    raw = sane;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &raw);
    e.b = buf;
    e.cap = cap;
    e.len = e.pos = 0;
    e.prompt = prompt;
    e.plen = visible_width(prompt);
    e.cols = 80;
    e.rows = 24;
    if (ioctl(0, TIOCGWINSZ, &ws) == 0) {
        if (ws.ws_col > 10) e.cols = ws.ws_col;
        if (ws.ws_row > 1) e.rows = ws.ws_row;
    }
    draw_prompt(&e);
    refresh(&e);
    long result = -1;
    int pending = -1;
    while (result < 0) {
        int c = pending >= 0 ? pending : rdc();
        pending = -1;
        if (c != 9) tabs = 0;
        switch (c) {
        case -1:
            result = 0;
            break;
        case '\r': case '\n':
            e.pos = e.len;
            refresh(&e);
            wr("\r\n");
            buf[e.len++] = '\n';
            buf[e.len] = 0;
            result = e.len;
            break;
        case 3:                              /* ^C: drop the line */
            move_cursor(&e, e.painted);
            wr("^C\r\n");
            e.len = e.pos = 0;
            hidx = nhist;
            draw_prompt(&e);
            refresh(&e);
            break;
        case 4:                              /* ^D: end of input on an empty line */
            if (e.len == 0) { wr("\r\n"); result = 0; break; }
            if (e.pos < e.len) { cut(&e, e.pos, nextc(&e, e.pos)); refresh(&e); }
            break;
        case 127: case 8:                    /* backspace */
            if (e.pos > 0) {
                cut(&e, prevc(&e, e.pos), e.pos);
                refresh(&e);
            }
            break;
        case 9:                              /* Tab */
            tabs++;
            if (complete(&e, tabs > 1)) tabs = 0;
            refresh(&e);
            break;
        case 1: e.pos = 0; refresh(&e); break;            /* ^A */
        case 5: e.pos = e.len; refresh(&e); break;        /* ^E */
        case 2: e.pos = prevc(&e, e.pos); refresh(&e); break;        /* ^B */
        case 6: e.pos = nextc(&e, e.pos); refresh(&e); break;        /* ^F */
        case 11: cut(&e, e.pos, e.len); refresh(&e); break; /* ^K */
        case 21: cut(&e, 0, e.pos); refresh(&e); break;     /* ^U */
        case 23: {                                        /* ^W */
            long p = e.pos;
            while (p > 0 && e.b[p - 1] == ' ') p--;
            while (p > 0 && e.b[p - 1] != ' ') p--;
            cut(&e, p, e.pos);
            refresh(&e);
            break;
        }
        case 12:                                          /* ^L */
            wr("\033[H\033[2J");
            draw_prompt(&e);
            refresh(&e);
            break;
        case 27: {                                        /* escape sequences */
            int a = rdc(), b;
            if (a != '[' && a != 'O') break;
            b = rdc();
            if (b >= '0' && b <= '9') {                   /* ESC [ n ~ */
                int t = rdc();
                if (t == '~' && b == '3' && e.pos < e.len) cut(&e, e.pos, nextc(&e, e.pos));
                if (t == '~' && (b == '1' || b == '7')) e.pos = 0;
                if (t == '~' && (b == '4' || b == '8')) e.pos = e.len;
                refresh(&e);
                break;
            }
            if (b == 'A' || b == 'B') {                   /* history */
                if (hidx == nhist) { e.b[e.len] = 0; strncpy(saved, e.b, sizeof saved - 1); saved[sizeof saved - 1] = 0; }
                if (b == 'A' && hidx > 0) hidx--;
                else if (b == 'B' && hidx < nhist) hidx++;
                set_line(&e, hidx == nhist ? saved : hist[hidx]);
            }
            if (b == 'C') e.pos = nextc(&e, e.pos);
            if (b == 'D') e.pos = prevc(&e, e.pos);
            if (b == 'H') e.pos = 0;
            if (b == 'F') e.pos = e.len;
            refresh(&e);
            break;
        }
        default:
            if (c >= 32) {
                char key[4];
                int n = 1;
                key[0] = (char)c;
#ifndef __trivm__
                int extra = c >= 0xf0 && c <= 0xf4 ? 3 : c >= 0xe0 && c < 0xf0 ? 2 :
                            c >= 0xc2 && c < 0xe0 ? 1 : 0;
                while (extra-- > 0) {
                    int byte = rdc();
                    if (byte < 0 || !CONT(byte)) { pending = byte; break; }
                    key[n++] = (char)byte;
                }
#endif
                if (e.len + n <= e.cap - 2) insert(&e, key, n);
                refresh(&e);
            }
        }
    }
    tcsetattr(0, TCSANOW, &sane);
    if (result > 0) hist_add(buf, 1);
    return result;
}
