/* stty - show or set the settings of the terminal on standard input
 * (<termios.h>), as POSIX says:
 *
 *   stty           the settings that differ from `stty sane`
 *   stty -a        all of them
 *   stty -g        all of them as one operand that sets them back
 *   stty OPERAND... set: a flag (echo, -echo, icanon, ...), a character
 *                  (intr ^C, erase ^?, eof ^D; ^- or undef disables
 *                  it), min N, time N, a speed (N, ispeed N, ospeed N),
 *                  a combination (raw, -raw, cooked, sane, nl, -nl, ek,
 *                  evenp, oddp, parity, -parity), rows N, cols N, size
 *
 * All of the flags are stored; the console acts on those <termios.h>
 * lists. sane is the settings a terminal starts with
 * (os/kernel/tty.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <sys/ioctl.h>

enum { I, O, C, L };                    /* which flag word */
/* a flag, or (field) one value of a field of several bits, which is
 * shown when the field has it and cannot be negated */
struct flag { char *name; int w; long mask, bits; int field; };
static struct flag flags[] = {
    { "parenb", C, PARENB, PARENB }, { "parodd", C, PARODD, PARODD },
    { "cs5", C, CSIZE, CS5, 1 }, { "cs6", C, CSIZE, CS6, 1 }, { "cs7", C, CSIZE, CS7, 1 }, { "cs8", C, CSIZE, CS8, 1 },
    { "hupcl", C, HUPCL, HUPCL }, { "hup", C, HUPCL, HUPCL }, { "cstopb", C, CSTOPB, CSTOPB },
    { "cread", C, CREAD, CREAD }, { "clocal", C, CLOCAL, CLOCAL },
    { "ignbrk", I, IGNBRK, IGNBRK }, { "brkint", I, BRKINT, BRKINT }, { "ignpar", I, IGNPAR, IGNPAR },
    { "parmrk", I, PARMRK, PARMRK }, { "inpck", I, INPCK, INPCK }, { "istrip", I, ISTRIP, ISTRIP },
    { "inlcr", I, INLCR, INLCR }, { "igncr", I, IGNCR, IGNCR }, { "icrnl", I, ICRNL, ICRNL },
    { "ixon", I, IXON, IXON }, { "ixoff", I, IXOFF, IXOFF }, { "ixany", I, IXANY, IXANY },
    { "imaxbel", I, IMAXBEL, IMAXBEL }, { "iutf8", I, IUTF8, IUTF8 },
    { "opost", O, OPOST, OPOST }, { "olcuc", O, OLCUC, OLCUC }, { "onlcr", O, ONLCR, ONLCR },
    { "ocrnl", O, OCRNL, OCRNL }, { "onocr", O, ONOCR, ONOCR }, { "onlret", O, ONLRET, ONLRET },
    { "ofill", O, OFILL, OFILL }, { "ofdel", O, OFDEL, OFDEL },
    { "tab0", O, TABDLY, TAB0, 1 }, { "tab3", O, TABDLY, TAB3, 1 },
    { "isig", L, ISIG, ISIG }, { "icanon", L, ICANON, ICANON }, { "iexten", L, IEXTEN, IEXTEN },
    { "echo", L, ECHO, ECHO }, { "echoe", L, ECHOE, ECHOE }, { "echok", L, ECHOK, ECHOK },
    { "echonl", L, ECHONL, ECHONL }, { "noflsh", L, NOFLSH, NOFLSH }, { "tostop", L, TOSTOP, TOSTOP },
    { "echoctl", L, ECHOCTL, ECHOCTL }, { "echoprt", L, ECHOPRT, ECHOPRT }, { "echoke", L, ECHOKE, ECHOKE },
    { 0, 0, 0, 0, 0 }
};
struct cchar { char *name; int i; };
static struct cchar cchars[] = {
    { "intr", VINTR }, { "quit", VQUIT }, { "erase", VERASE }, { "kill", VKILL }, { "eof", VEOF },
    { "eol", VEOL }, { "eol2", VEOL2 }, { "start", VSTART }, { "stop", VSTOP }, { "susp", VSUSP },
    { "rprnt", VREPRINT }, { "werase", VWERASE }, { "lnext", VLNEXT }, { "discard", VDISCARD },
    { 0, 0 }
};
static long bauds[] = { 0, 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400 };

static tcflag_t *word(struct termios *t, int w)
{
    return w == I ? &t->c_iflag : w == O ? &t->c_oflag : w == C ? &t->c_cflag : &t->c_lflag;
}

/* what a terminal starts with (os/kernel/tty.c tty_setup), the speed kept */
static void sane(struct termios *t)
{
    long speed = cfgetospeed(t);
    memset(t, 0, sizeof *t);
    t->c_iflag = ICRNL;
    t->c_oflag = OPOST | ONLCR;
    t->c_cflag = CS8;
    t->c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN;
    t->c_cc[VINTR] = 3; t->c_cc[VQUIT] = 28; t->c_cc[VERASE] = 127; t->c_cc[VKILL] = 21;
    t->c_cc[VEOF] = 4; t->c_cc[VSTART] = 17; t->c_cc[VSTOP] = 19; t->c_cc[VSUSP] = 26;
    t->c_cc[VWERASE] = 23; t->c_cc[VMIN] = 1;
    cfsetispeed(t, speed);
    cfsetospeed(t, speed);
}

static void putcc(long c)
{
    if (c == _POSIX_VDISABLE) printf("<undef>");
    else if (c == 127) printf("^?");
    else if (c >= 0 && c < 32) printf("^%c", (int)(c + 64));
    else printf("%c", (int)c);
}

/* the settings; all, or those that differ from ref */
static void show(struct termios *t, struct termios *ref)
{
    struct winsize ws;
    int i, n = 0, w;
    long sp = cfgetospeed(t) % 16;
    printf("speed %ld baud;", bauds[sp < 0 ? sp + 16 : sp]);
    if (ioctl(0, TIOCGWINSZ, &ws) == 0) printf(" rows %ld; columns %ld;", (long)ws.ws_row, (long)ws.ws_col);
    printf("\n");
    for (i = 0; cchars[i].name; i++) {
        long c = t->c_cc[cchars[i].i];
        if (ref && c == ref->c_cc[cchars[i].i]) continue;
        printf("%s%s = ", n && n % 6 == 0 ? "\n" : n ? " " : "", cchars[i].name);
        putcc(c);
        printf(";");
        n++;
    }
    if (!ref || t->c_cc[VMIN] != ref->c_cc[VMIN] || t->c_cc[VTIME] != ref->c_cc[VTIME])
        printf("%smin = %ld; time = %ld;", n ? " " : "", (long)t->c_cc[VMIN], (long)t->c_cc[VTIME]), n++;
    if (n) printf("\n");
    for (w = C; ; w = w == C ? I : w == I ? O : w == O ? L : -1) {
        if (w < 0) break;
        n = 0;
        for (i = 0; flags[i].name; i++) {
            struct flag *f = &flags[i];
            long v = *word(t, f->w) & f->mask;
            if (f->w != w || !strcmp(f->name, "hup")) continue;
            if (ref && v == (*word(ref, f->w) & f->mask)) continue;
            if (f->field) {                      /* a field: show the value it has */
                if (v != f->bits) continue;
                printf("%s%s", n++ ? " " : "", f->name);
            } else
                printf("%s%s%s", n++ ? " " : "", v ? "" : "-", f->name);
        }
        if (n) printf("\n");
    }
}

/* -g: the four flag words and every c_cc, in hex */
static void showg(struct termios *t)
{
    int i;
    printf("%lx:%lx:%lx:%lx", (long)t->c_iflag, (long)t->c_oflag, (long)t->c_cflag, (long)t->c_lflag);
    for (i = 0; i < NCCS; i++) printf(":%lx", (long)t->c_cc[i]);
    printf("\n");
}

static int setg(struct termios *t, char *s)
{
    long v[4 + NCCS];
    int i;
    char *e;
    for (i = 0; i < 4 + NCCS; i++) {
        v[i] = strtol(s, &e, 16);
        if (e == s || (*e != ':' && *e) || (*e == 0) != (i == 3 + NCCS)) return 0;
        s = e + 1;
    }
    for (i = 0; i < 4 + NCCS; i++) if (v[i] < 0) return 0;   /* stty -g never writes one */
    t->c_iflag = v[0]; t->c_oflag = v[1]; t->c_cflag = v[2]; t->c_lflag = v[3];
    for (i = 0; i < NCCS; i++) t->c_cc[i] = v[4 + i];
    return 1;
}

static int bad(char *what, char *arg)
{
    fprintf(stderr, "stty: %s%s%s\n", what, arg ? ": " : "", arg ? arg : "");
    exit(1);
}

static long number(char *s)
{
    char *e;
    long n = strtol(s, &e, 10);
    if (e == s || *e || n < 0) bad("not a number", s);
    return n;
}

static long ccvalue(char *s)
{
    if (!strcmp(s, "^-") || !strcmp(s, "undef")) return _POSIX_VDISABLE;
    if (s[0] == '^' && s[1] && !s[2]) return s[1] == '?' ? 127 : s[1] & 31;
    if (s[0] && !s[1]) return s[0];
    bad("not a character", s);
    return 0;
}

static long speedcode(char *s)
{
    long n = number(s);
    int i;
    for (i = 0; i < 16; i++) if (bauds[i] == n) return i;
    return bad("no such speed", s);
}

/* a combination mode; 0 if s is none */
static int combo(struct termios *t, char *s)
{
    if (!strcmp(s, "sane")) sane(t);
    else if (!strcmp(s, "raw")) {
        t->c_iflag &= ~(IGNBRK | BRKINT | IGNPAR | PARMRK | INPCK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF);
        t->c_oflag &= ~OPOST;
        t->c_lflag &= ~(ISIG | ICANON | IEXTEN);
        t->c_cc[VMIN] = 1;
        t->c_cc[VTIME] = 0;
    } else if (!strcmp(s, "-raw") || !strcmp(s, "cooked")) {
        t->c_iflag |= BRKINT | ICRNL;
        t->c_oflag |= OPOST;
        t->c_lflag |= ISIG | ICANON | IEXTEN;
    } else if (!strcmp(s, "nl")) t->c_iflag &= ~ICRNL;
    else if (!strcmp(s, "-nl")) { t->c_iflag |= ICRNL; t->c_iflag &= ~(INLCR | IGNCR); }
    else if (!strcmp(s, "ek")) { t->c_cc[VERASE] = 127; t->c_cc[VKILL] = 21; }
    else if (!strcmp(s, "evenp") || !strcmp(s, "parity")) {
        t->c_cflag = (t->c_cflag & ~(CSIZE | PARODD)) | PARENB | CS7;
    } else if (!strcmp(s, "oddp")) t->c_cflag = (t->c_cflag & ~CSIZE) | PARENB | PARODD | CS7;
    else if (!strcmp(s, "-evenp") || !strcmp(s, "-parity") || !strcmp(s, "-oddp"))
        t->c_cflag = (t->c_cflag & ~(CSIZE | PARENB | PARODD)) | CS8;
    else return 0;
    return 1;
}

int main(int argc, char **argv)
{
    struct termios t, ref;
    struct winsize ws;
    int i, j, setws = 0;

    if (tcgetattr(0, &t) < 0) bad("standard input is not a terminal", 0);
    if (argc == 2 && !strcmp(argv[1], "-a")) { show(&t, 0); return 0; }
    if (argc == 2 && !strcmp(argv[1], "-g")) { showg(&t); return 0; }
    if (argc == 1) { ref = t; sane(&ref); show(&t, &ref); return 0; }
    if (ioctl(0, TIOCGWINSZ, &ws) < 0) memset(&ws, 0, sizeof ws);
    for (i = 1; i < argc; i++) {
        char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        int neg = a[0] == '-';
        if (a[0] == '-' && (a[1] == 'a' || a[1] == 'g') && !a[2]) bad("-a and -g take no operands", 0);
        if (combo(&t, a)) continue;
        if (strchr(a, ':') && setg(&t, a)) continue;
        for (j = 0; flags[j].name && strcmp(flags[j].name, a + neg); j++) ;
        if (flags[j].name) {
            tcflag_t *w = word(&t, flags[j].w);
            if (neg && flags[j].field) bad("cannot negate", a);
            *w = (*w & ~flags[j].mask) | (neg ? 0 : flags[j].bits);
            continue;
        }
        for (j = 0; cchars[j].name && strcmp(cchars[j].name, a); j++) ;
        if (cchars[j].name || !strcmp(a, "min") || !strcmp(a, "time") || !strcmp(a, "ispeed") ||
            !strcmp(a, "ospeed") || !strcmp(a, "rows") || !strcmp(a, "cols") || !strcmp(a, "columns")) {
            if (!v) bad("missing argument to", a);
            i++;
            if (cchars[j].name) t.c_cc[cchars[j].i] = ccvalue(v);
            else if (!strcmp(a, "min")) t.c_cc[VMIN] = number(v);
            else if (!strcmp(a, "time")) t.c_cc[VTIME] = number(v);
            else if (!strcmp(a, "ispeed")) cfsetispeed(&t, speedcode(v));
            else if (!strcmp(a, "ospeed")) cfsetospeed(&t, speedcode(v));
            else if (!strcmp(a, "rows")) { ws.ws_row = number(v); setws = 1; }
            else { ws.ws_col = number(v); setws = 1; }
            continue;
        }
        if (!strcmp(a, "size")) { printf("%ld %ld\n", (long)ws.ws_row, (long)ws.ws_col); continue; }
        if (a[0] >= '0' && a[0] <= '9') {
            long c = speedcode(a);
            cfsetispeed(&t, c);
            cfsetospeed(&t, c);
            continue;
        }
        bad("unknown operand", a);
    }
    if (tcsetattr(0, TCSADRAIN, &t) < 0) bad("cannot set the terminal", 0);
    if (setws && ioctl(0, TIOCSWINSZ, &ws) < 0) bad("cannot set the window size", 0);
    return 0;
}
