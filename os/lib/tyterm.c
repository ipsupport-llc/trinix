/* tyterm.c - terminal lifecycle, events and frame output for Tryton.
 * Text is code points on trivm, UTF-8 on byte machines. */
#include <tryton.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <termcap.h>

static int active, registered;
static int wakefd[2] = { -1, -1 };
static struct termios saved;
static int sigs[] = { SIGINT, SIGWINCH, SIGHUP, SIGTERM, SIGQUIT, SIGTSTP };
static struct sigaction old[6];
static volatile sig_atomic_t interrupted, resized;
static char caps[2048], area[2048];
static char *keycaps[10];
static char *names[] = { "LEFT", "RIGHT", "UP", "DOWN", "HOME", "END", "PGUP", "PGDN", "DELETE", "BACKSPACE" };
static char *ids[] = { "kl", "kr", "ku", "kd", "kh", "@7", "kP", "kN", "kD", "kb" };

void ty_term_stop(void)
{
    if (!active) return;
    active = 0;
    tcsetattr(0, TCSANOW, &saved);
    char *s = "\033[?2004l\033[0m\033[?25h\033[?1049l";
    write(1, s, strlen(s));
    for (int i = 0; i < 6; i++) sigaction(sigs[i], &old[i], 0);
    close(wakefd[0]); close(wakefd[1]);
    wakefd[0] = wakefd[1] = -1;
}

static void event(int sig)
{
    if (sig == SIGWINCH || sig == SIGINT) {
        int keep = errno;
        char c = 1;
        if (sig == SIGWINCH) resized = 1;
        else interrupted = 1;
        /* A self-pipe closes the race between checking flags and poll. */
        if (wakefd[1] >= 0) write(wakefd[1], &c, 1);
        errno = keep;
        return;
    }
    ty_term_stop();
    raise(sig);
}

long ty_term_start(void)
{
    struct termios raw;
    if (active) return 1;
    if (!isatty(0) || !isatty(1)) return 0;
    if (tcgetattr(0, &saved) < 0) ty_raise(ty_oserror(errno, 0));
    if (pipe(wakefd) < 0) ty_raise(ty_oserror(errno, 0));
    for (int i = 0; i < 2; i++) {
        fcntl(wakefd[i], F_SETFL, O_NONBLOCK);
        fcntl(wakefd[i], F_SETFD, FD_CLOEXEC);
    }
    raw = saved;
    cfmakeraw(&raw);
    raw.c_lflag |= ISIG;                    /* Ctrl-C interrupts socket waits */
    raw.c_cc[VSUSP] = 0;                    /* suspension needs an explicit signal */
    if (tcsetattr(0, TCSANOW, &raw) < 0) {
        int err = errno;
        close(wakefd[0]); close(wakefd[1]);
        wakefd[0] = wakefd[1] = -1;
        ty_raise(ty_oserror(err, 0));
    }
    active = 1;
    interrupted = resized = 0;
    for (int i = 0; i < 6; i++) {
        struct sigaction a;
        memset(&a, 0, sizeof a);
        a.sa_handler = event;
        sigemptyset(&a.sa_mask);
        sigaction(sigs[i], &a, &old[i]);
    }
    if (!registered) { atexit(ty_term_stop); registered = 1; }
    char *term = getenv("TERM"), *p = area;
    memset(keycaps, 0, sizeof keycaps);
    if (term && tgetent(caps, term) > 0)
        for (int i = 0; i < 10; i++) keycaps[i] = tgetstr(ids[i], &p);
    /* bracketed paste: a terminal that knows it wraps pasted text in
     * ESC [200~ .. ESC [201~, so its newlines are text, not Enter */
    ty_term_frame("\033[?1049h\033[?25l\033[2J\033[?2004h");
    return 1;
}

TyList *ty_term_size(void)
{
    struct winsize w;
    memset(&w, 0, sizeof w);
    ioctl(1, TIOCGWINSZ, &w);
    return ty_lit(2, w.ws_row > 0 ? (long)w.ws_row : 24L, w.ws_col > 0 ? (long)w.ws_col : 80L);
}

void ty_term_frame(char *s)
{
    long n = strlen(s), off = 0;
    /* One write normally; finish a short or signal-interrupted write. */
    while (off < n) {
        long k = write(1, s + off, n - off);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) ty_raise(ty_oserror(k < 0 ? errno : EIO, 0));
        off += k;
    }
}

char *ty_term_move(long row, long col)
{
    char b[80];
    snprintf(b, sizeof b, "\033[%ld;%ldH", row < 0 ? 1 : row + 1, col < 0 ? 1 : col + 1);
    return ty_scatn(1, b);
}

char *ty_term_style(long fg, long bg, long bold)
{
    char b[80];
    snprintf(b, sizeof b, "\033[0;%ld;%ld;%ldm", bold ? 1L : 22L,
        fg >= 0 && fg <= 7 ? 30 + fg : 39L, bg >= 0 && bg <= 7 ? 40 + bg : 49L);
    return ty_scatn(1, b);
}

/* Number of C chars in the next code point. Malformed UTF-8 is one cell. */
static long step(char *s)
{
#ifdef __trivm__
    return *s ? 1 : 0;
#else
    unsigned char c = (unsigned char)*s;
    int n = c >= 194 && c < 224 ? 2 : c >= 224 && c < 240 ? 3 : c >= 240 && c < 245 ? 4 : 1;
    for (int i = 1; i < n; i++) if ((unsigned char)s[i] < 128 || (unsigned char)s[i] >= 192) return 1;
    return *s ? n : 0;
#endif
}

long ty_term_columns(char *s)
{
    long n = 0;
    while (*s) { s += step(s); n++; }
    return n;
}

char *ty_term_cut(char *s, long start, long count)
{
    while (*s && start > 0) { s += step(s); start--; }
    char *p = s;
    while (*p && count > 0) { p += step(p); count--; }
    char *r = ty_gcleaf(p - s + 1);
    memcpy(r, s, p - s); r[p - s] = 0;
    return r;
}

char *ty_term_decode(char *s)
{
    static char *seq[] = { "\033[A", "\033[B", "\033[C", "\033[D", "\033[H", "\033[F", "\033[1~", "\033[4~", "\033[7~", "\033[8~", "\033[5~", "\033[6~", "\033[3~", "\033OA", "\033OB", "\033OC", "\033OD", "\033OH", "\033OF", "\033h", "\033e", "\033u", "\033d", "\033l", "\033r", "\033p", "\033n" };
    static char *val[] = { "UP", "DOWN", "RIGHT", "LEFT", "HOME", "END", "HOME", "END", "HOME", "END", "PGUP", "PGDN", "DELETE", "UP", "DOWN", "RIGHT", "LEFT", "HOME", "END", "HOME", "END", "UP", "DOWN", "LEFT", "RIGHT", "PGUP", "PGDN" };
    for (int i = 0; i < 27; i++) if (!strcmp(s, seq[i])) return val[i];
    if (!strcmp(s, "\r") || !strcmp(s, "\n")) return "ENTER";
    if (!strcmp(s, "\033\r") || !strcmp(s, "\033\n")) return "ALT-ENTER";
    if (!strcmp(s, "\033[200~")) return "PASTE";
    if (!strcmp(s, "\033[201~")) return "PASTE-END";
    if (!strcmp(s, "\b") || !strcmp(s, "\177")) return "BACKSPACE";
    if (!strcmp(s, "\t")) return "TAB";
    if (!strcmp(s, "\033")) return "ESCAPE";
    if (*s && !s[1] && *s < 27) {
        char b[7] = "CTRL-A"; b[5] = 'A' + *s - 1;
        return ty_scatn(1, b);
    }
    if (*s == '\033') return "UNKNOWN";
    return s;
}

static unsigned char keypush[64];
static int keypush_len, keypush_at;

static int readchar(char *c, long ms)
{
    if (keypush_at < keypush_len) {
        *c = keypush[keypush_at++];
        if (keypush_at == keypush_len) keypush_at = keypush_len = 0;
        return 1;
    }
    struct pollfd p[2];
    p[0].fd = 0; p[0].events = POLLIN; p[0].revents = 0;
    p[1].fd = wakefd[0]; p[1].events = POLLIN; p[1].revents = 0;
    int n = poll(p, wakefd[0] >= 0 ? 2 : 1, ms < -1 ? -1 : ms);
    if (n < 0) { if (errno == EINTR) return 0; ty_raise(ty_oserror(errno, 0)); }
    if (!n) return 0;
    if (p[1].revents & POLLIN) {
        char drain[64];
        while (read(wakefd[0], drain, sizeof drain) > 0) { }
        return 0;
    }
    n = read(0, c, 1);
    if (n < 0) { if (errno == EINTR) return 0; ty_raise(ty_oserror(errno, 0)); }
    return n ? 1 : -1;
}

char *ty_term_key(long ms)
{
    char b[64];
    if (interrupted) { interrupted = 0; return "CTRL-C"; }
    if (resized) { resized = 0; return "RESIZE"; }
    int n = readchar(b, ms);
    if (!n) {
        if (interrupted) { interrupted = 0; return "CTRL-C"; }
        if (resized) { resized = 0; return "RESIZE"; }
        return "";
    }
    if (n < 0) return "EOF";
    int k = 1;
    if (b[0] == 27) {
        while (k < 63 && readchar(b + k, 60) > 0) {
            k++; b[k] = 0;
            for (int i = 0; i < 10; i++) if (keycaps[i] && !strcmp(b, keycaps[i])) return names[i];
            if (k == 2 && b[1] != '[' && b[1] != 'O') break;
            if (k >= 3 && ((b[k-1] >= 'A' && b[k-1] <= 'Z') || b[k-1] == '~')) break;
        }
    }
#ifndef __trivm__
    else {
        unsigned char c = (unsigned char)b[0];
        int need = c >= 194 && c < 224 ? 2 : c >= 224 && c < 240 ? 3 : c >= 240 && c < 245 ? 4 : 1;
        while (k < need && readchar(b + k, 60) > 0) k++;
    }
#endif
    b[k] = 0;
    char *decoded = ty_term_decode(ty_scatn(1, b));
    if (!strcmp(decoded, "UNKNOWN") && b[0] == 27 && k == 2 && b[1] != '\r' && b[1] != '\n') {
        memcpy(keypush, b + 1, k - 1);
        keypush_len = k - 1;
        keypush_at = 0;
        return "ESCAPE";
    }
    return decoded;
}
