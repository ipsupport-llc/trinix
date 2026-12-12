/* moused [-d] - the mouse on the screen's terminals (moused(8)).
 *
 * Reads the mice's records from /dev/mouse (mouse(4)) and does what the
 * kernel's screen terminal did itself before: the pointer moves a cell
 * for every 8 x 16 counts (an absolute pointer, QEMU's tablet, places
 * it); the left button selects (a click a cell, a double click a word,
 * a triple click the line, dragging extends) and copies when released;
 * the middle or right button pastes what was copied (in ESC [200~ ..
 * ESC [201~ when the program asked for bracketed paste); the wheel
 * scrolls a full-screen program by three lines a notch (the arrow
 * keys). A program that asked for mouse reports (xterm modes 1000,
 * 1002, 1003, SGR 1006) gets those instead, with no selection.
 *
 * The kernel draws: moused tells it where the pointer is and what is
 * selected (sys/mouse.h). Each of those calls names the terminal shown
 * when moused looked; when another is shown by then the call fails
 * (EAGAIN) and the next record starts from the new one.
 *
 * -d prints the records instead, for tests and for a look at what a
 * mouse sends. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mouse.h>

#define READY "/var/run/moused.ready"
#define CLIP_MAX 4096
#define CLICK_MS 400
#define ROW_MAX 512

static int fd;
static struct mouse_state st;
static long px, py;                     /* the pointer in counts: 8 x 16 a cell */
static long held;                       /* the buttons as last seen */
static long last_vt = -1, ptr_x = -1, ptr_y = -1;
static int dragging, unit;              /* unit: 1 cells, 2 words, 3 lines */
static long ax, ay;                     /* where the selection was started */
static long sx0, sy0, sx1, sy1;         /* what is highlighted, in reading order */
static int sel_on;
static char clip[CLIP_MAX];
static long nclip;
static long click_ms, click_x = -1, click_y = -1;
static int clicks;

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int cells(long req, long x0, long y0, long x1, long y1)
{
    struct mouse_cells c;
    c.vt = st.vt;
    c.x0 = x0;
    c.y0 = y0;
    c.x1 = x1;
    c.y1 = y1;
    return ioctl(fd, req, &c);
}

static void input(const char *s, long n, int paste)
{
    for (long done = 0; done < n; ) {
        struct mouse_input in;
        long k = n - done > CLIP_MAX ? CLIP_MAX : n - done;
        in.vt = st.vt;
        in.buf = (long)(s + done);
        in.len = k;
        in.paste = paste;
        if (ioctl(fd, MOUSE_INPUT, &in) < 0) return;
        done += k;
    }
}

static void report(long button, int press, long x, long y)
{
    struct mouse_report r;
    r.vt = st.vt;
    r.button = button;
    r.press = press;
    r.x = x;
    r.y = y;
    ioctl(fd, MOUSE_REPORT, &r);
}

/* the text of the cells (x0, y0)..(x1, y1) into buf: its length */
static long text(long x0, long y0, long x1, long y1, char *buf, long len)
{
    struct mouse_text t;
    t.vt = st.vt;
    t.x0 = x0;
    t.y0 = y0;
    t.x1 = x1;
    t.y1 = y1;
    t.buf = (long)buf;
    t.len = len;
    long n = ioctl(fd, MOUSE_TEXT, &t);
    return n < 0 ? 0 : n;
}

/* row y's cells as code points (one a cell; past its text, blanks) */
static void row_cells(long y, long *cp)
{
    char buf[ROW_MAX * 4];
    long n = text(0, y, st.cols - 1, y, buf, sizeof buf), k = 0;
    for (long i = 0; i < n && k < st.cols; k++) {
        int c = (unsigned char)buf[i++];
        int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        long v = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
        for (; more > 0 && i < n; more--) v = v * 64 + ((unsigned char)buf[i++] & 63);
        cp[k] = v;
    }
    for (; k < st.cols; k++) cp[k] = ' ';
}

/* a word is a run of these; blanks and punctuation that ends words in a
 * shell line or code make their own runs */
static int word_char(long c)
{
    if (c >= 128) return 1;
    if (c <= ' ') return 0;
    return !strchr("()[]{}<>\"'`,;|&=", (int)c);
}

/* the run of cells like the one at (x, y): its first and last */
static void word_at(long x, long y, long *from, long *to)
{
    long cp[ROW_MAX];
    *from = *to = x;
    if (st.cols > ROW_MAX) return;
    row_cells(y, cp);
    int w = word_char(cp[x]);
    long a = x, b = x;
    while (a > 0 && (w ? word_char(cp[a - 1]) : cp[a - 1] == cp[x])) a--;
    while (b < st.cols - 1 && (w ? word_char(cp[b + 1]) : cp[b + 1] == cp[x])) b++;
    *from = a;
    *to = b;
}

/* the selection from where it was started to (x, y), whole words or
 * lines when it was started with two or three clicks, highlighted */
static void select_to(long x, long y)
{
    int forward = y > ay || (y == ay && x >= ax);
    long x0 = forward ? ax : x, y0 = forward ? ay : y, x1 = forward ? x : ax, y1 = forward ? y : ay;
    if (unit == 3) {
        x0 = 0;
        x1 = st.cols - 1;
    } else if (unit == 2) {
        long a, b;
        word_at(x0, y0, &a, &b);
        x0 = a;
        word_at(x1, y1, &a, &b);
        x1 = b;
    }
    if (cells(MOUSE_SELECT, x0, y0, x1, y1) < 0) return;
    sel_on = 1;
    sx0 = x0;
    sy0 = y0;
    sx1 = x1;
    sy1 = y1;
}

static void copy(void)
{
    if (sel_on) nclip = text(sx0, sy0, sx1, sy1, clip, sizeof clip);
}

/* a program that asked for mouse reports: presses, releases, drags or
 * all motion as it asked, the wheel as buttons 64 and 65 */
static void to_program(long buttons, long x, long y, long wheel, int moved)
{
    static const long code[3] = { 0, 2, 1 };   /* left, right, middle */
    long pressed = buttons & ~held, released = held & ~buttons;
    for (int i = 0; i < 3; i++) {
        if (pressed & (1 << i)) report(code[i], 1, x, y);
        if (released & (1 << i)) report(code[i], 0, x, y);
    }
    if (moved && (st.mode == 1003 || (st.mode == 1002 && buttons))) {
        long b = buttons & 1 ? 0 : buttons & 4 ? 1 : buttons & 2 ? 2 : 3;
        report(32 + b, 1, x, y);
    }
    for (; wheel > 0; wheel--) report(64, 1, x, y);
    for (; wheel < 0; wheel++) report(65, 1, x, y);
}

/* nobody asked for reports: select, copy, paste, scroll */
static void on_screen(long buttons, long x, long y, long wheel, int moved)
{
    long pressed = buttons & ~held, released = held & ~buttons;
    if (pressed & 1) {
        long t = now_ms();
        clicks = t - click_ms <= CLICK_MS && x == click_x && y == click_y ? clicks % 3 + 1 : 1;
        click_ms = t;
        click_x = x;
        click_y = y;
        unit = clicks;
        ax = x;
        ay = y;
        dragging = 1;
        select_to(x, y);
    } else if (dragging && moved) {
        select_to(x, y);
    }
    if ((released & 1) && dragging) {
        dragging = 0;
        copy();
    }
    if ((pressed & 6) && nclip) input(clip, nclip, 1);
    if (wheel && st.alt) {
        const char *k = wheel > 0 ? (st.app_cursor ? "\033OA" : "\033[A") : (st.app_cursor ? "\033OB" : "\033[B");
        for (long n = wheel > 0 ? wheel : -wheel; n > 0; n--)
            for (int r = 0; r < 3; r++) input(k, 3, 0);
    }
}

static void event(const struct mouse_event *e)
{
    if (ioctl(fd, MOUSE_STATE, &st) < 0) return;
    if (st.vt != last_vt) {                  /* another terminal: the kernel cleared its highlight */
        last_vt = st.vt;
        sel_on = dragging = 0;
        ptr_x = -1;
    }
    long wpx = st.cols * 8, hpx = st.rows * 16;
    if (e->flags & MOUSE_ABS) {
        px = e->xmax > 0 ? e->x * (wpx - 1) / e->xmax : 0;
        py = e->ymax > 0 ? e->y * (hpx - 1) / e->ymax : 0;
    } else {
        px += e->dx;
        py += e->dy;
    }
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    if (px > wpx - 1) px = wpx - 1;
    if (py > hpx - 1) py = hpx - 1;
    long x = px / 8, y = py / 16;
    int moved = x != ptr_x || y != ptr_y;
    if (st.mode) to_program(e->buttons, x, y, e->wheel, moved);
    else on_screen(e->buttons, x, y, e->wheel, moved);
    held = e->buttons;
    if (moved && cells(MOUSE_POINTER, x, y, 0, 0) == 0) {
        ptr_x = x;
        ptr_y = y;
    }
}

int main(int argc, char **argv)
{
    int dump = argc == 2 && !strcmp(argv[1], "-d");
    if (argc > 1 && !dump) {
        fprintf(stderr, "usage: moused [-d]\n");
        return 2;
    }
    fd = open("/dev/mouse", O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "moused: /dev/mouse: %s\n", strerror(errno));
        return 1;
    }
    if (!dump && ioctl(fd, MOUSE_STATE, &st) < 0) {
        fprintf(stderr, "moused: no screen here (%s)\n", strerror(errno));
        return 1;
    }
    if (!dump) {
        int r = open(READY, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (r >= 0) close(r);
    }
    struct mouse_event ev[16];
    for (;;) {
        long n = read(fd, ev, sizeof ev);
        if (n < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "moused: read: %s\n", strerror(errno));
            return 1;
        }
        for (long i = 0; i < n / (long)sizeof ev[0]; i++) {
            if (dump) {
                printf("buttons %ld dx %ld dy %ld wheel %ld", ev[i].buttons, ev[i].dx, ev[i].dy, ev[i].wheel);
                if (ev[i].flags & MOUSE_ABS) printf(" at %ld %ld of %ld %ld", ev[i].x, ev[i].y, ev[i].xmax, ev[i].ymax);
                printf("\n");
                fflush(stdout);
            } else {
                event(&ev[i]);
            }
        }
    }
}
