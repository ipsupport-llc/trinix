/* vt.c - the screen's terminals: an xterm-compatible emulator over a
 * grid of cells, NVT terminals of which the screen shows one.
 *
 * What it understands is the contract of /etc/termcap's xterm entry
 * (init sets TERM=xterm) plus what the base system's programs send:
 * cursor motion (CUU CUD CUF CUB CNL CPL CHA VPA CUP HPA), erase (ED EL
 * ECH), insert and delete of characters and lines (ICH DCH IL DL), the
 * insert mode (IRM), scrolling (SU SD, IND RI NEL, the scroll region
 * DECSTBM), SGR (bold, dim, underline, reverse; 8, 16, 256 and direct
 * colours brought to the 16 of the palette), saving the cursor (DECSC
 * DECRC, SCOSC SCORC), the modes DECCKM, DECAWM, DECTCEM and the
 * alternate screen (?47 ?1047 ?1049), the reports DSR (5n, 6n) and DA,
 * tab stops every 8 columns, G0/G1 with DEC line drawing (ESC ( 0, SO,
 * SI). Text is UTF-8 on machines whose text is bytes (TEXT_UTF8), a code
 * point a character on trivm. A sequence is parsed by its ECMA-48
 * classes (parameters 0x30-3f, intermediates 0x20-2f, a final 0x40-7e)
 * whether or not it means anything here, so nothing unknown prints;
 * OSC and DCS strings are skipped to their terminator.
 *
 * Erasing paints the current background, as xterm does. A line feed in
 * the last row of the scroll region scrolls it; when the region is the
 * whole screen the driver moves the picture (fbcon.c changes the
 * scan-out address) and only the new row is painted. Terminal 0 also
 * shows the kernel's messages. All of it runs under the big kernel lock
 * (tty writes, kprintf, the keyboard thread); a panic on another hart may
 * interleave, so every cell access is checked against the grid. */
#include "kernel.h"
#include "vt.h"
#include "font8x16.h"
#include <sys/mouse.h>

struct vt {
    unsigned int *cell, *saved;          /* the grid; the main screen while the alternate shows */
    int x, y, wrap;                      /* the cursor; wrap: the last column is written (xn) */
    int top, bot;                        /* the scroll region, rows [top, bot) */
    int fg, bg, bold, dim, ul, rev;      /* the attributes new text gets */
    int sx, sy, sfg, sbg, sbold, sdim, sul, srev, sg;   /* DECSC */
    int show_cursor, app_cursor, autowrap, insert, alt;
    int mouse, mouse_sgr;                /* mouse reports asked for: 1000, 1002, 1003; SGR form (1006) */
    int bracketed;                       /* bracketed paste asked for (2004) */
    int g[2], gl;                        /* G0, G1: 1 for DEC line drawing; which one is in use */
    int state, np, priv, inter;          /* the parser */
    long par[16];
    int utf_left;                        /* UTF-8 continuation bytes still to come */
    long utf_cp;
};

static struct vt vts[NVT];
static const struct vt_ops *ops;
static int cols, rows, shown = -1;
static char *textbuf;
static long textmax;

/* what moused (mouse.c, sys/mouse.h) shows on the screen: the pointer's
 * cell, and a selection from (sx0, sy0) to (sx1, sy1) in reading order
 * on the terminal shown; the policy that moves them is the daemon's */
static int ptr_on, ptr_x, ptr_y, has_sel, sx0, sy0, sx1, sy1;
static char *mtext;                      /* MOUSE_TEXT's and MOUSE_INPUT's page */
#define MTEXT_MAX 4096

enum { S_TEXT, S_ESC, S_CSI, S_STR, S_STR_ESC };

int vt_screen(void) { return ops != 0; }

/* ---- the font: the kernel's own (font8x16.h) and a loaded one ---- */

static long nloaded;
static unsigned int *loaded_codes;        /* ascending */
static unsigned char *loaded_bits;
static long loaded_pages;

static long find_code(const unsigned int *codes, long n, long cp)
{
    long lo = 0, hi = n - 1;
    while (lo <= hi) {
        long mid = (lo + hi) / 2;
        if ((long)codes[mid] == cp) return mid;
        if ((long)codes[mid] < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static const unsigned char *ascii_glyph[128];   /* filled at a font change: no search for ASCII */

static const unsigned char *find_glyph(long cp);

const unsigned char *vt_glyph(long cp)
{
    if (cp >= 0 && cp < 128) {
        if (!ascii_glyph[cp]) ascii_glyph[cp] = find_glyph(cp);
        return ascii_glyph[cp];
    }
    return find_glyph(cp);
}

static const unsigned char *find_glyph(long cp)
{
    long i = nloaded ? find_code(loaded_codes, nloaded, cp) : -1;
    if (i >= 0) return loaded_bits + i * VT_FONT_H;
    int lo = 1, hi = FONT_GLYPHS - 1;           /* font_codes[0] is the stand-in, not searched */
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_codes[mid] == cp) return font_bits[mid];
        if (font_codes[mid] < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    i = nloaded ? find_code(loaded_codes, nloaded, 0xfffd) : -1;
    return i >= 0 ? loaded_bits + i * VT_FONT_H : font_bits[0];
}

#define CELL(cp, fg, bg, ul) ((unsigned int)(cp) | (unsigned int)(fg) << 21 | (unsigned int)(bg) << 25 | \
                              (unsigned int)((ul) != 0) << 29)

static unsigned int blank_cell(struct vt *v) { return CELL(' ', 7, v->bg, 0); }

static unsigned int make_cell(struct vt *v, long cp)
{
    int fg = v->fg, bg = v->bg;
    if (v->bold && fg < 8) fg += 8;
    if (v->dim && !v->bold) fg = fg == 7 || fg == 15 ? 8 : fg;
    if (v->rev) { int t = fg; fg = bg; bg = t; }
    return CELL(cp, fg, bg, v->ul);
}

static int is_shown(struct vt *v) { return ops && v == &vts[shown]; }

static int selected(int x, int y)
{
    if (!has_sel) return 0;
    long a = (long)sy0 * cols + sx0, b = (long)sy1 * cols + sx1, i = (long)y * cols + x;
    if (a > b) { long t = a; a = b; b = t; }
    return i >= a && i <= b;
}

/* the pointer's cell and a selection show with their colours swapped */
static unsigned int shown_cell(struct vt *v, int x, int y)
{
    unsigned int c = v->cell[y * cols + x];
    int inv = selected(x, y) != (ptr_on && !v->mouse && x == ptr_x && y == ptr_y);
    if (inv) c = (c & ~(0xffU << 21)) | (unsigned int)VT_BG(c) << 21 | (unsigned int)VT_FG(c) << 25;
    return c;
}

/* where the cursor is drawn on the screen, if it is: drawn once at the
 * end of a write (vt_sync), taken off once before the next output */
static int cur_on, cur_x, cur_y;

static void paint(struct vt *v, int x, int y)
{
    if (!is_shown(v)) return;
    if (cur_on && x == cur_x && y == cur_y) ops->cursor(x, y, shown_cell(v, x, y), 1);
    else ops->draw(x, y, shown_cell(v, x, y));
}

static void put_cell(struct vt *v, int x, int y, unsigned int c)
{
    if (x < 0 || y < 0 || x >= cols || y >= rows) return;
    if (v->cell[y * cols + x] == c) return;   /* full-screen programs rewrite what is there */
    v->cell[y * cols + x] = c;
    paint(v, x, y);
}

static void cursor(struct vt *v, int on)
{
    if (!is_shown(v)) return;
    if (!on) {
        if (!cur_on) return;
        cur_on = 0;
        if (cur_x < cols && cur_y < rows) ops->draw(cur_x, cur_y, shown_cell(v, cur_x, cur_y));
        return;
    }
    int x = v->x < cols ? v->x : cols - 1;
    if (!v->show_cursor || v->y < 0 || v->y >= rows) { cursor(v, 0); return; }
    if (cur_on && cur_x == x && cur_y == v->y) return;
    cursor(v, 0);
    cur_on = 1;
    cur_x = x;
    cur_y = v->y;
    ops->cursor(x, v->y, shown_cell(v, x, v->y), 1);
}

static void paint_rows(struct vt *v, int from, int to)
{
    for (int y = from; y < to; y++)
        for (int x = 0; x < cols; x++) paint(v, x, y);
}

static void erase(struct vt *v, int x0, int y0, int x1, int y1)   /* [x0, x1) of each row y0..y1-1 */
{
    unsigned int b = blank_cell(v);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) put_cell(v, x, y, b);
}

/* rows [top, bot) up by n (n > 0) or down by -n; new rows blank */
static void clear_selection(void);

static void scroll(struct vt *v, int top, int bot, int n)
{
    if (top < 0 || bot > rows || top >= bot || n == 0) return;
    if (is_shown(v)) { clear_selection(); cursor(v, 0); }   /* the text they covered moves */
    int h = bot - top, k = n > 0 ? n : -n;
    if (k > h) k = h;
    unsigned int b = blank_cell(v);
    if (n > 0) {
        for (int y = top; y < bot - k; y++)
            for (int x = 0; x < cols; x++) v->cell[y * cols + x] = v->cell[(y + k) * cols + x];
        for (int y = bot - k; y < bot; y++)
            for (int x = 0; x < cols; x++) v->cell[y * cols + x] = b;
        if (is_shown(v) && top == 0 && bot == rows && k == 1 && ops->scroll_up()) paint_rows(v, bot - 1, bot);
        else paint_rows(v, top, bot);
    } else {
        for (int y = bot - 1; y >= top + k; y--)
            for (int x = 0; x < cols; x++) v->cell[y * cols + x] = v->cell[(y - k) * cols + x];
        for (int y = top; y < top + k; y++)
            for (int x = 0; x < cols; x++) v->cell[y * cols + x] = b;
        paint_rows(v, top, bot);
    }
}

static void line_feed(struct vt *v)
{
    v->wrap = 0;
    if (v->y == v->bot - 1) scroll(v, v->top, v->bot, 1);
    else if (v->y < rows - 1) v->y++;
}

static void reverse_index(struct vt *v)
{
    v->wrap = 0;
    if (v->y == v->top) scroll(v, v->top, v->bot, -1);
    else if (v->y > 0) v->y--;
}

static void reset(struct vt *v)
{
    v->x = v->y = v->wrap = 0;
    v->top = 0;
    v->bot = rows;
    v->fg = 7;
    v->bg = 0;
    v->bold = v->dim = v->ul = v->rev = 0;
    v->show_cursor = v->autowrap = 1;
    v->app_cursor = v->insert = 0;
    v->g[0] = v->g[1] = v->gl = 0;
    v->mouse = v->mouse_sgr = v->bracketed = 0;
    v->state = S_TEXT;
    v->utf_left = 0;
    v->sx = v->sy = 0;
    v->sfg = 7;
    v->sbg = v->sbold = v->sdim = v->sul = v->srev = v->sg = 0;
}

static void save_cursor(struct vt *v)
{
    v->sx = v->x; v->sy = v->y; v->sfg = v->fg; v->sbg = v->bg; v->sbold = v->bold;
    v->sdim = v->dim; v->sul = v->ul; v->srev = v->rev; v->sg = v->gl;
}

static void restore_cursor(struct vt *v)
{
    v->x = v->sx < cols ? v->sx : cols - 1; v->y = v->sy < rows ? v->sy : rows - 1;
    v->fg = v->sfg; v->bg = v->sbg; v->bold = v->sbold; v->dim = v->sdim; v->ul = v->sul;
    v->rev = v->srev; v->gl = v->sg; v->wrap = 0;
}

/* the DEC special graphics set, 0x5f..0x7e, as code points */
static const unsigned short dec_graphics[32] = {
    0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b,
    0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c,
    0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
};

static void print(struct vt *v, long cp)
{
    if (v->g[v->gl] && cp >= 0x5f && cp <= 0x7e) cp = dec_graphics[cp - 0x5f];
    if (v->wrap && v->autowrap) {
        v->x = 0;
        line_feed(v);
    }
    if (v->x >= cols) v->x = cols - 1;
    if (v->insert)
        for (int x = cols - 1; x > v->x; x--) put_cell(v, x, v->y, v->cell[v->y * cols + x - 1]);
    if (cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000)) cp = 0xfffd;
    put_cell(v, v->x, v->y, make_cell(v, cp));
    if (v->x == cols - 1) v->wrap = 1;
    else v->x++;
}

static void reply(struct vt *v, const char *s)
{
    struct tty *t = &ttys[VT_TTY(v - vts)];
    while (*s) tty_input(t, *s++);
}

static void put_num(char **p, long n)
{
    char d[24];
    int k = 0;
    do { d[k++] = (char)('0' + n % 10); n /= 10; } while (n);
    while (k) *(*p)++ = d[--k];
}

static long arg(struct vt *v, int i, long dflt)
{
    return i < v->np && v->par[i] > 0 ? v->par[i] : dflt;
}

/* a 256-colour or direct colour, brought to the nearest of the 16 */
static int nearest16(long r, long g, long b)
{
    int bright = r > 170 || g > 170 || b > 170;
    long t = bright ? 170 : 64;
    int c = (r > t ? 1 : 0) | (g > t ? 2 : 0) | (b > t ? 4 : 0);
    if (!c && (r > 64 || g > 64 || b > 64)) return 8;
    return c + (bright && c ? 8 : 0);
}

static int color256(long n)
{
    if (n < 16) return (int)n;
    if (n >= 232) { long l = 8 + (n - 232) * 10; return l < 64 ? 0 : l < 128 ? 8 : l < 200 ? 7 : 15; }
    n -= 16;
    static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
    return nearest16(lv[n / 36], lv[n / 6 % 6], lv[n % 6]);
}

static void sgr(struct vt *v)
{
    if (v->np == 0) v->par[v->np++] = 0;
    for (int i = 0; i < v->np; i++) {
        long a = v->par[i];
        if (a == 0) { v->fg = 7; v->bg = 0; v->bold = v->dim = v->ul = v->rev = 0; }
        else if (a == 1) v->bold = 1;
        else if (a == 2) v->dim = 1;
        else if (a == 4) v->ul = 1;
        else if (a == 7) v->rev = 1;
        else if (a == 21 || a == 22) v->bold = v->dim = 0;
        else if (a == 24) v->ul = 0;
        else if (a == 27) v->rev = 0;
        else if (a >= 30 && a <= 37) v->fg = (int)a - 30;
        else if (a == 39) v->fg = 7;
        else if (a >= 40 && a <= 47) v->bg = (int)a - 40;
        else if (a == 49) v->bg = 0;
        else if (a >= 90 && a <= 97) v->fg = (int)a - 90 + 8;
        else if (a >= 100 && a <= 107) v->bg = (int)a - 100 + 8;
        else if ((a == 38 || a == 48) && i + 1 < v->np) {
            int c = -1;
            if (v->par[i + 1] == 5 && i + 2 < v->np) { c = color256(v->par[i + 2]); i += 2; }
            else if (v->par[i + 1] == 2 && i + 4 < v->np) {
                c = nearest16(v->par[i + 2], v->par[i + 3], v->par[i + 4]);
                i += 4;
            } else i = v->np;
            if (c >= 0) { if (a == 38) v->fg = c; else v->bg = c; }
        }
    }
}

static void set_alt(struct vt *v, int on, int with_cursor)
{
    if (on == v->alt) return;
    if (on) {
        if (with_cursor) save_cursor(v);
        for (long i = 0; i < (long)rows * cols; i++) v->saved[i] = v->cell[i];
        v->alt = 1;
        erase(v, 0, 0, cols, rows);
    } else {
        for (long i = 0; i < (long)rows * cols; i++) v->cell[i] = v->saved[i];
        v->alt = 0;
        if (with_cursor) restore_cursor(v);
        paint_rows(v, 0, rows);
    }
}

static void mode(struct vt *v, int on)
{
    for (int i = 0; i < (v->np ? v->np : 1); i++) {
        long m = v->np ? v->par[i] : 0;
        if (v->priv == '?') {
            if (m == 1) v->app_cursor = on;
            else if (m == 7) v->autowrap = on;
            else if (m == 25) v->show_cursor = on;
            else if (m == 47 || m == 1047) set_alt(v, on, 0);
            else if (m == 1049) set_alt(v, on, 1);
            else if (m == 1048) { if (on) save_cursor(v); else restore_cursor(v); }
            else if (m == 1000 || m == 1002 || m == 1003) v->mouse = on ? (int)m : 0;
            else if (m == 1006) v->mouse_sgr = on;
            else if (m == 2004) v->bracketed = on;
        } else if (!v->priv && m == 4) v->insert = on;
    }
}

static void csi(struct vt *v, int final)
{
    char buf[48], *p = buf;
    long n = arg(v, 0, 1);
    if (v->inter) {                          /* DECSTR (ESC [ ! p) and the like */
        if (v->inter == '!' && final == 'p') { int a = v->alt; reset(v); v->alt = a; }
        return;
    }
    if (v->priv && v->priv != '?' && final != 'c') return;
    switch (final) {
    case '@':
        for (int x = cols - 1; x >= v->x + n; x--) put_cell(v, x, v->y, v->cell[v->y * cols + x - n]);
        erase(v, v->x, v->y, v->x + n < cols ? v->x + n : cols, v->y + 1);
        break;
    case 'A': v->y = v->y - n >= v->top || v->y < v->top ? (v->y - n > 0 ? v->y - n : 0) : v->top; break;
    case 'B': case 'e': v->y = v->y + n < v->bot || v->y >= v->bot ? (v->y + n < rows ? v->y + n : rows - 1) : v->bot - 1; break;
    case 'C': case 'a': v->x = v->x + n < cols ? v->x + n : cols - 1; break;
    case 'D': v->x = v->x > n ? v->x - n : 0; break;
    case 'E': v->x = 0; v->y = v->y + n < rows ? v->y + n : rows - 1; break;
    case 'F': v->x = 0; v->y = v->y > n ? v->y - n : 0; break;
    case 'G': case '`': v->x = n <= cols ? n - 1 : cols - 1; break;
    case 'd': v->y = n <= rows ? n - 1 : rows - 1; break;
    case 'H': case 'f':
        v->y = arg(v, 0, 1) <= rows ? arg(v, 0, 1) - 1 : rows - 1;
        v->x = arg(v, 1, 1) <= cols ? arg(v, 1, 1) - 1 : cols - 1;
        break;
    case 'I': for (long i = 0; i < n; i++) v->x = (v->x + 8) / 8 * 8 < cols ? (v->x + 8) / 8 * 8 : cols - 1; break;
    case 'Z': for (long i = 0; i < n; i++) v->x = v->x > 0 ? (v->x - 1) / 8 * 8 : 0; break;
    case 'J':
        if (arg(v, 0, 0) == 0) { erase(v, v->x, v->y, cols, v->y + 1); erase(v, 0, v->y + 1, cols, rows); }
        else if (arg(v, 0, 0) == 1) { erase(v, 0, 0, cols, v->y); erase(v, 0, v->y, v->x + 1, v->y + 1); }
        else erase(v, 0, 0, cols, rows);
        break;
    case 'K':
        if (arg(v, 0, 0) == 0) erase(v, v->x, v->y, cols, v->y + 1);
        else if (arg(v, 0, 0) == 1) erase(v, 0, v->y, v->x + 1, v->y + 1);
        else erase(v, 0, v->y, cols, v->y + 1);
        break;
    case 'X': erase(v, v->x, v->y, v->x + n < cols ? v->x + n : cols, v->y + 1); break;
    case 'L': if (v->y >= v->top && v->y < v->bot) { scroll(v, v->y, v->bot, (int)-n); v->x = 0; } break;
    case 'M': if (v->y >= v->top && v->y < v->bot) { scroll(v, v->y, v->bot, (int)n); v->x = 0; } break;
    case 'P':
        for (int x = v->x; x < cols; x++)
            put_cell(v, x, v->y, x + n < cols ? v->cell[v->y * cols + x + n] : blank_cell(v));
        break;
    case 'S': scroll(v, v->top, v->bot, (int)n); break;
    case 'T': scroll(v, v->top, v->bot, (int)-n); break;
    case 'm': sgr(v); break;
    case 'h': mode(v, 1); break;
    case 'l': mode(v, 0); break;
    case 'r': {
        long t = arg(v, 0, 1), b = arg(v, 1, rows);
        if (b > rows) b = rows;
        if (t < b) { v->top = (int)t - 1; v->bot = (int)b; v->x = 0; v->y = 0; }
        break;
    }
    case 's': save_cursor(v); break;
    case 'u': restore_cursor(v); break;
    case 'n':
        if (arg(v, 0, 0) == 5) reply(v, "\033[0n");
        else if (arg(v, 0, 0) == 6) {
            *p++ = 033; *p++ = '['; put_num(&p, v->y + 1); *p++ = ';';
            put_num(&p, (v->x < cols ? v->x : cols - 1) + 1); *p++ = 'R'; *p = 0;
            reply(v, buf);
        }
        break;
    case 'c':
        if (!v->priv && arg(v, 0, 0) == 0) reply(v, "\033[?1;2c");   /* a VT100 with advanced video */
        break;
    }
    v->wrap = 0;
}

static void escape(struct vt *v, int c)
{
    if (v->inter) {                          /* ESC ( 0 and the other designations */
        if (v->inter == '(' || v->inter == ')') v->g[v->inter == ')'] = c == '0';
        return;
    }
    switch (c) {
    case '7': save_cursor(v); break;
    case '8': restore_cursor(v); break;
    case 'D': line_feed(v); break;
    case 'E': v->x = 0; line_feed(v); break;
    case 'M': reverse_index(v); break;
    case 'c': reset(v); set_alt(v, 0, 0); erase(v, 0, 0, cols, rows); break;
    }
}

static void control(struct vt *v, int c)
{
    switch (c) {
    case '\r': v->x = 0; v->wrap = 0; break;
    case '\n': case 013: case 014: line_feed(v); break;
    case '\b': if (v->x >= cols) v->x = cols - 1; if (v->x > 0) v->x--; v->wrap = 0; break;
    case '\t': v->x = (v->x + 8) / 8 * 8 < cols ? (v->x + 8) / 8 * 8 : cols - 1; break;
    case 016: v->gl = 1; break;
    case 017: v->gl = 0; break;
    }
}

static void feed(struct vt *v, long c)
{
    if (c == 030 || c == 032) { v->state = S_TEXT; return; }   /* CAN, SUB: the sequence is off */
    if (c == 033 && v->state != S_STR) { v->state = S_ESC; v->inter = 0; return; }
    switch (v->state) {
    case S_STR:                              /* OSC, DCS, APC, PM: to BEL or ESC \ */
        if (c == 7) v->state = S_TEXT;
        else if (c == 033) v->state = S_STR_ESC;
        return;
    case S_STR_ESC:
        v->state = c == '\\' ? S_TEXT : S_STR;
        return;
    case S_ESC:
        if (c >= 0x20 && c <= 0x2f) { v->inter = (int)c; return; }
        v->state = S_TEXT;
        if (!v->inter && c == '[') {
            v->state = S_CSI;
            v->np = v->priv = v->inter = 0;
            v->par[0] = 0;
            return;
        }
        if (!v->inter && (c == ']' || c == 'P' || c == '_' || c == '^' || c == 'X')) { v->state = S_STR; return; }
        if (c >= 0x30 && c <= 0x7e) escape(v, (int)c);
        return;
    case S_CSI:
        if (c < 0x20) { control(v, (int)c); return; }      /* a control inside a sequence acts */
        if (c >= '0' && c <= '9') {
            if (!v->np) v->np = 1;
            if (v->par[v->np - 1] < 100000) v->par[v->np - 1] = v->par[v->np - 1] * 10 + c - '0';
        } else if (c == ';' || c == ':') {
            if (!v->np) v->np = 1;
            if (v->np < 16) v->par[v->np++] = 0;
        } else if (c >= 0x3c && c <= 0x3f) {
            if (!v->np && !v->priv) v->priv = (int)c;
        } else if (c >= 0x20 && c <= 0x2f) v->inter = (int)c;
        else if (c >= 0x40 && c <= 0x7e) { v->state = S_TEXT; csi(v, (int)c); }
        else v->state = S_TEXT;
        return;
    }
    if (c < 0x20 || c == 0x7f) { control(v, (int)c); return; }
    if (c >= 0x80 && c < 0xa0) return;       /* C1 controls: nothing here */
    print(v, c);
}

/* one byte (a code point on trivm) of output to terminal v */
static void putc_vt(struct vt *v, int c)
{
    long cp = c;
    if (TEXT_UTF8) {
        unsigned int b = (unsigned int)c & 0xff;
        if (v->utf_left) {
            if ((b & 0xc0) == 0x80) {
                v->utf_cp = v->utf_cp << 6 | (b & 0x3f);
                if (--v->utf_left) return;
                cp = v->utf_cp;
            } else {
                v->utf_left = 0;
                feed(v, 0xfffd);
                cp = b;
            }
        } else if (b >= 0xc0 && b < 0xf8) {
            v->utf_left = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : 1;
            v->utf_cp = b & (0x3f >> v->utf_left);
            return;
        } else if (b >= 0x80) cp = 0xfffd;
        else cp = b;
    }
    feed(v, cp);
}

void vt_output(int i, int c)
{
    if (!ops || i < 0 || i >= NVT) return;
    cursor(&vts[i], 0);
    putc_vt(&vts[i], c);
}

/* the end of a write, of a key's echo, of a kernel line: the cursor */
void vt_sync(int i)
{
    if (ops && i >= 0 && i < NVT) cursor(&vts[i], 1);
}

/* the kernel's text goes past terminal 0's parser: a message that
 * arrives inside a program's escape sequence neither ends it nor is
 * taken for its parameters */
void vt_klog(int c)
{
    if (!ops) return;
    struct vt *v = &vts[0];
    cursor(v, 0);
    if (c == '\n') { v->x = 0; line_feed(v); cursor(v, 1); }
    else if (c >= 0x20 && c < 0x7f) print(v, c);
    else if (c == '\r' || c == '\t' || c == '\b') control(v, c);
}

static void repaint(void)
{
    struct vt *v = &vts[shown];
    cur_on = 0;
    ops->clear();
    unsigned int b = CELL(' ', 7, 0, 0);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++)
            if (v->cell[y * cols + x] != b) ops->draw(x, y, v->cell[y * cols + x]);
    cursor(v, 1);
}

void vt_switch(int n)
{
    if (!ops || n < 0 || n >= NVT || n == shown) return;
    has_sel = 0;
    cursor(&vts[shown], 0);
    shown = n;
    repaint();
}

void vt_key(int c)
{
    if (!ops) return;
    tty_input(&ttys[VT_TTY(shown)], c);
    vt_sync(shown);                          /* the echo */
}

int vt_cursor_app(void) { return ops && vts[shown].app_cursor; }

void vt_attach(int c, int r, const struct vt_ops *o)
{
    if (ops || c < 2 || r < 2) return;
    long n = (long)c * r;
    long pages = (2 * NVT * n * (long)sizeof(unsigned int) + PAGE - 1) / PAGE;
    unsigned int *mem = (unsigned int *)frames_alloc((int)pages);
    textmax = 64 + n * 4 + r;                /* UTF-8: up to 4 bytes a cell */
    textbuf = frames_alloc((int)((textmax + PAGE - 1) / PAGE));
    if (!mem || !textbuf) { kprintf("vt: no memory for the screen's terminals\n"); return; }
    cols = c;
    rows = r;
    for (int i = 0; i < NVT; i++) {
        struct vt *v = &vts[i];
        v->cell = mem + 2 * i * n;
        v->saved = v->cell + n;
        reset(v);
        unsigned int b = blank_cell(v);
        for (long k = 0; k < n; k++) v->cell[k] = v->saved[k] = b;
        struct tty *t = &ttys[VT_TTY(i)];
        t->ws[0] = r;
        t->ws[1] = c;
    }
    shown = 0;
    ops = o;
    ops->clear();
    for (long i = 0; i < klog_len(); i++) vt_klog(klog_at(i));   /* what the kernel said before */
    cursor(&vts[0], 1);
}

static void put_utf8(char **p, long cp)
{
    if (cp < 0x80) *(*p)++ = (char)cp;
    else if (cp < 0x800) { *(*p)++ = (char)(0xc0 | cp >> 6); *(*p)++ = (char)(0x80 | (cp & 0x3f)); }
    else if (cp < 0x10000) {
        *(*p)++ = (char)(0xe0 | cp >> 12);
        *(*p)++ = (char)(0x80 | (cp >> 6 & 0x3f));
        *(*p)++ = (char)(0x80 | (cp & 0x3f));
    } else {
        *(*p)++ = (char)(0xf0 | cp >> 18);
        *(*p)++ = (char)(0x80 | (cp >> 12 & 0x3f));
        *(*p)++ = (char)(0x80 | (cp >> 6 & 0x3f));
        *(*p)++ = (char)(0x80 | (cp & 0x3f));
    }
}

long vt_text_size(void) { return ops ? textmax : 0; }

/* the shown terminal as text: a line "vt N cursor X Y size COLSxROWS",
 * then its rows without trailing blanks, in UTF-8 */
long vt_text(char *buf, long max)
{
    if (!ops || max < textmax) return 0;
    struct vt *v = &vts[shown];
    char *p = buf;
    const char *h = "vt ";
    while (*h) *p++ = *h++;
    put_num(&p, shown); h = " cursor "; while (*h) *p++ = *h++;
    put_num(&p, v->x < cols ? v->x : cols - 1); *p++ = ' '; put_num(&p, v->y);
    h = " size "; while (*h) *p++ = *h++;
    put_num(&p, cols); *p++ = 'x'; put_num(&p, rows); *p++ = '\n';
    for (int y = 0; y < rows; y++) {
        int end = cols;
        while (end > 0 && VT_CP(v->cell[y * cols + end - 1]) == ' ') end--;
        for (int x = 0; x < end; x++) put_utf8(&p, VT_CP(v->cell[y * cols + x]));
        *p++ = '\n';
    }
    return p - buf;
}

/* VT_SETFONT: a font replaces the loaded one (count 0: back to the
 * kernel's own); every terminal shows it at once */
static long set_font(long va)
{
    struct vt_font f;
    if (cur->uid != 0) return -EPERM;
    if (copyin(cur, (char *)&f, va, sizeof f) < 0) return -EFAULT;
    if (f.count < 0 || f.count > 65536) return -EINVAL;
    long pages = (f.count * ((long)sizeof(unsigned int) + VT_FONT_H) + PAGE - 1) / PAGE;
    unsigned int *codes = 0;
    unsigned char *bits = 0;
    if (f.count) {
        codes = (unsigned int *)frames_alloc((int)pages);
        if (!codes) return -ENOMEM;
        bits = (unsigned char *)(codes + f.count);
        if (copyin(cur, (char *)codes, f.codes, f.count * (long)sizeof(unsigned int)) < 0 ||
            copyin(cur, (char *)bits, f.bits, f.count * VT_FONT_H) < 0) {
            frames_release(codes, pages);
            return -EFAULT;
        }
        for (long i = 0; i < f.count; i++)
            if (codes[i] > 0x10ffff || (i && codes[i] <= codes[i - 1])) {
                frames_release(codes, pages);
                return -EINVAL;
            }
    }
    if (loaded_codes) frames_release(loaded_codes, loaded_pages);
    loaded_codes = codes;
    loaded_bits = bits;
    loaded_pages = pages;
    nloaded = f.count;
    for (int i = 0; i < 128; i++) ascii_glyph[i] = 0;
    if (ops) repaint();
    return 0;
}

long vt_ioctl(int i, long req, long va)
{
    long n;
    switch (req) {
    case VT_ACTIVATE:
        if (cur->uid != 0) return -EPERM;
        if (va < 1 || va > NVT) return -ENXIO;
        vt_switch((int)va - 1);
        return 0;
    case VT_GETACTIVE:
        n = shown;
        return copyout(cur, va, (char *)&n, sizeof n) < 0 ? -EFAULT : 0;
    case VT_SETFONT:
        return set_font(va);
    }
    (void)i;
    return -EINVAL;
}

static void clear_selection(void)
{
    if (!has_sel) return;
    int a = sy0 < sy1 ? sy0 : sy1, b = sy0 < sy1 ? sy1 : sy0;
    has_sel = 0;
    if (ops) paint_rows(&vts[shown], a, b + 1);
}

/* cells a..b (reading order) of v as text into out: UTF-8, a newline
 * between rows, without the blanks at the end of each; its length */
static long cells_text(struct vt *v, long a, long b, char *out, long max)
{
    long n = 0;
    for (long i = a; i <= b && n < max - 8; ) {
        long row = i / cols, end = row * cols + cols - 1 < b ? row * cols + cols - 1 : b;
        long last = end;
        while (last >= i && VT_CP(v->cell[last]) == ' ') last--;
        char *p = out + n;
        for (long k = i; k <= last && p - out < max - 8; k++) put_utf8(&p, VT_CP(v->cell[k]));
        n = p - out;
        if (end < b) out[n++] = '\n';
        i = end + 1;
    }
    return n;
}

/* an xterm mouse report: button b (0 left, 1 middle, 2 right, 3
 * release, 64/65 the wheel, +32 motion) at cell x, y */
static void report(struct vt *v, int b, int press, int x, int y)
{
    char buf[40], *p = buf;
    *p++ = 033; *p++ = '[';
    if (v->mouse_sgr) {
        *p++ = '<'; put_num(&p, b); *p++ = ';'; put_num(&p, x + 1); *p++ = ';'; put_num(&p, y + 1);
        *p++ = press ? 'M' : 'm';
    } else {
        if (x > 222 || y > 222) return;
        *p++ = 'M';
        *p++ = (char)(32 + (press ? b : 3 + (b & ~3)));
        *p++ = (char)(33 + x);
        *p++ = (char)(33 + y);
    }
    *p = 0;
    reply(v, buf);
}

/* the reader of /dev/mouse closed it: no pointer, no highlight */
void vt_mouse_release(void)
{
    if (!ops) return;
    clear_selection();
    if (ptr_on) { ptr_on = 0; paint(&vts[shown], ptr_x, ptr_y); }
}

static int cell_ok(long x, long y) { return x >= 0 && y >= 0 && x < cols && y < rows; }

/* /dev/mouse's ioctls (sys/mouse.h; mouse.c checked the caller): each
 * acting one names the terminal it means and fails with EAGAIN when
 * another is shown by now */
long vt_mouse_ioctl(long req, long va)
{
    if (!ops) return -ENXIO;
    struct vt *v = &vts[shown];
    if (req == MOUSE_STATE) {
        struct mouse_state st;
        st.vt = shown;
        st.cols = cols;
        st.rows = rows;
        st.mode = v->mouse;
        st.sgr = v->mouse_sgr;
        st.alt = v->alt;
        st.app_cursor = v->app_cursor;
        st.bracketed = v->bracketed;
        return copyout(cur, va, (char *)&st, sizeof st) < 0 ? -EFAULT : 0;
    }
    if (req == MOUSE_POINTER || req == MOUSE_SELECT) {
        struct mouse_cells c;
        if (copyin(cur, (char *)&c, va, sizeof c) < 0) return -EFAULT;
        if (c.vt != shown) return -EAGAIN;
        if (req == MOUSE_POINTER) {
            if (c.x0 >= 0 && !cell_ok(c.x0, c.y0)) return -EINVAL;
            int was = ptr_on, ox = ptr_x, oy = ptr_y;
            ptr_on = c.x0 >= 0;
            if (ptr_on) { ptr_x = (int)c.x0; ptr_y = (int)c.y0; }
            if (was && (!ptr_on || ox != ptr_x || oy != ptr_y)) paint(v, ox, oy);
            if (ptr_on) paint(v, ptr_x, ptr_y);
        } else {
            if (c.x0 >= 0 && (!cell_ok(c.x0, c.y0) || !cell_ok(c.x1, c.y1))) return -EINVAL;
            int a = has_sel ? (sy0 < sy1 ? sy0 : sy1) : rows, b = has_sel ? (sy0 < sy1 ? sy1 : sy0) : -1;
            has_sel = c.x0 >= 0;
            if (has_sel) {
                sx0 = (int)c.x0; sy0 = (int)c.y0; sx1 = (int)c.x1; sy1 = (int)c.y1;
                if (sy0 < a) a = sy0;
                if (sy1 < a) a = sy1;
                if (sy0 > b) b = sy0;
                if (sy1 > b) b = sy1;
            }
            if (a <= b) paint_rows(v, a, b + 1);
        }
        vt_sync(shown);
        return 0;
    }
    if (!mtext) mtext = frames_alloc(1);
    if (!mtext) return -ENOMEM;
    if (req == MOUSE_TEXT) {
        struct mouse_text t;
        if (copyin(cur, (char *)&t, va, sizeof t) < 0) return -EFAULT;
        if (t.vt != shown) return -EAGAIN;
        if (!cell_ok(t.x0, t.y0) || !cell_ok(t.x1, t.y1) || t.len < 0) return -EINVAL;
        long a = t.y0 * cols + t.x0, b = t.y1 * cols + t.x1;
        if (a > b) { long x = a; a = b; b = x; }
        long n = cells_text(v, a, b, mtext, MTEXT_MAX);
        if (n > t.len) n = t.len;
        return copyout(cur, t.buf, mtext, n) < 0 ? -EFAULT : n;
    }
    if (req == MOUSE_INPUT) {
        struct mouse_input in;
        if (copyin(cur, (char *)&in, va, sizeof in) < 0) return -EFAULT;
        if (in.vt != shown) return -EAGAIN;
        if (in.len < 0 || in.len > MTEXT_MAX) return -EINVAL;
        if (copyin(cur, mtext, in.buf, in.len) < 0) return -EFAULT;
        struct tty *t = &ttys[VT_TTY(shown)];
        int wrap = in.paste && v->bracketed;
        if (wrap) reply(v, "\033[200~");
        for (long i = 0; i < in.len; i++) tty_input(t, in.paste && mtext[i] == '\n' ? '\r' : mtext[i]);
        if (wrap) reply(v, "\033[201~");
        vt_sync(shown);
        return 0;
    }
    if (req == MOUSE_REPORT) {
        struct mouse_report r;
        if (copyin(cur, (char *)&r, va, sizeof r) < 0) return -EFAULT;
        if (r.vt != shown) return -EAGAIN;
        if (!v->mouse) return -ENOENT;
        if (!cell_ok(r.x, r.y) || r.button < 0 || r.button > 127) return -EINVAL;
        report(v, (int)r.button, r.press != 0, (int)r.x, (int)r.y);
        vt_sync(shown);
        return 0;
    }
    return -EINVAL;
}
