/* top - an htop-style process viewer (also installed as htop).
 *
 *   a load bar for every hart (green user, red kernel), memory and disk
 *   bars, tasks, load average and uptime; below, the processes in
 *   colour with a selection bar.
 *
 * Keys: Up/Down (or k/j) move, P / M / T sort by CPU, memory, time,
 * F6 or s cycles the sort, F9 or K sends SIGTERM to the selected
 * process (twice in a row: SIGKILL), F10 or q quits.
 *
 * Runs in the terminal's alternate screen, so quitting gives back the
 * screen as it was. Without a terminal it prints two frames and exits.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <trinix.h>

#define MAXCPU 8
#define RESET "\033[0m"

static char *states = "-RRSZT";              /* by procinfo state (5: stopped) */
static long *last_pid, *last_ticks;           /* by slot; the kernel's table grows, so do these */
static long cpu_last[MAXCPU][3];              /* busy user, busy system, idle */
static struct termios old;
static int tty, rows = 24, cols = 80, sel, sortkey, killarmed = -1;
static char *sortname[] = { "CPU%", "MEM%", "TIME+" };

struct row { long pid, ppid, state, pages, ticks, pct, uid; char name[16]; };
static struct row *rows_;
static int nrows, nslots;

static void slots(int n)
{
    if (n <= nslots) return;
    int c = nslots ? nslots * 2 : 64;
    while (c < n) c *= 2;
    long *a = realloc(last_pid, c * sizeof(long)), *b = a ? realloc(last_ticks, c * sizeof(long)) : 0;
    if (a) last_pid = a;
    if (b) last_ticks = b;
    struct row *r = b ? realloc(rows_, c * sizeof(struct row)) : 0;
    if (!r) { fprintf(stderr, "top: out of memory\n"); exit(1); }
    rows_ = r;
    memset(last_pid + nslots, 0, (c - nslots) * sizeof(long));
    memset(last_ticks + nslots, 0, (c - nslots) * sizeof(long));
    nslots = c;
}

static void restore(void)
{
    printf("\033[?25h\033[?1049l");             /* cursor on, main screen */
    fflush(stdout);
    if (tty) tcsetattr(0, TCSANOW, &old);
}

static void on_signal(int sig)
{
    restore();
    _exit(128 + sig);
}

static long read_file(char *path, char *buf, long n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { buf[0] = 0; return 0; }
    long k = read(fd, buf, n - 1);
    close(fd);
    if (k < 0) k = 0;
    buf[k] = 0;
    return k;
}

static long field(char *text, char *key)          /* "Key: value" */
{
    char *p = strstr(text, key);
    return p ? atol(p + strlen(key)) : 0;
}

static char *user_of(long uid)
{
    static char name[16];
    struct passwd *p = getpwuid(uid);
    if (p) snprintf(name, sizeof name, "%.8s", p->pw_name);
    else snprintf(name, sizeof name, "%ld", uid);
    return name;
}

/* "  0[|||||||       45.2%]": green user, red kernel */
static void bar(char *label, long user_x10, long sys_x10, int width, char *text)
{
    int inner = width - (int)strlen(label) - 2, tl = (int)strlen(text);
    if (inner < tl + 1) inner = tl + 1;
    int room = inner - tl, u = (int)(user_x10 * room / 1000), s = (int)(sys_x10 * room / 1000);
    if (u < 0) u = 0;                            /* never wider than the bar */
    if (u > room) u = room;
    if (s < 0) s = 0;
    if (u + s > room) s = room - u;
    printf("\033[1;36m%s\033[0m\033[1m[\033[0m", label);
    printf("\033[32m");
    for (int i = 0; i < u; i++) putchar('|');
    printf("\033[31m");
    for (int i = 0; i < s; i++) putchar('|');
    printf(RESET);
    for (int i = u + s; i < room; i++) putchar(' ');
    printf("\033[2m%s\033[0m\033[1m]\033[0m", text);
}

#ifdef __trivm__
#define U "T"                         /* trytes */
#else
#define U "B"                         /* bytes on a binary machine */
#endif

static void human(long size, char *out, int n)
{
    if (size >= 1000000) snprintf(out, n, "%ld.%ldM" U, size / 1000000, size / 100000 % 10);
    else snprintf(out, n, "%ldk" U, size / 1000);
}

/* the hart bars, memory, disk, and the summary on the right */
static int header(long dt)
{
    char buf[1024], txt[32];
    int ncpu = 0, line = 0, half = cols / 2 - 1;
    long cu[MAXCPU], cs[MAXCPU];
    read_file("/proc/stat", buf, sizeof buf);
    for (char *p = buf; (p = strstr(p, "cpu")) && ncpu < MAXCPU; p++) {
        if (p[3] < '0' || p[3] > '9') continue;
        long u = 0, n = 0, s = 0, id = 0, h = atol(p + 3);
        char w[8];
        sscanf(p, "%s %ld %ld %ld %ld", w, &u, &n, &s, &id);
        if (h < 0 || h >= MAXCPU) continue;
        long du = u - cpu_last[h][0], ds = s - cpu_last[h][1], di = id - cpu_last[h][2], t = du + ds + di;
        cpu_last[h][0] = u;
        cpu_last[h][1] = s;
        cpu_last[h][2] = id;
        if (du < 0) du = 0;                      /* counters that went back: nothing */
        if (ds < 0) ds = 0;
        t = du + ds + (di > 0 ? di : 0);
        if (t <= 0) t = 1;
        cu[h] = du * 1000 / t;
        cs[h] = ds * 1000 / t;
        if (h + 1 > ncpu) ncpu = (int)h + 1;
    }
    (void)dt;
    /* right column: tasks, load, uptime */
    char right[4][96];
    int total = 0, running = 0;
    for (int i = 0; i < nrows; i++) {
        total++;
        if (rows_[i].state == 1 || rows_[i].state == 2) running++;
    }
    char la[64] = "?";
    read_file("/proc/loadavg", buf, sizeof buf);
    { char a[16], b[16], c[16]; if (sscanf(buf, "%s %s %s", a, b, c) == 3) snprintf(la, sizeof la, "%s %s %s", a, b, c); }
    read_file("/proc/uptime", buf, sizeof buf);
    long s = atol(buf);
    snprintf(right[0], 96, "\033[1;36mTasks: \033[1m%d\033[0m, \033[1;32m%d\033[0m running", total, running);
    snprintf(right[1], 96, "\033[1;36mLoad average: \033[0m\033[1m%s\033[0m", la);
    snprintf(right[2], 96, "\033[1;36mUptime: \033[0m\033[1m%02ld:%02ld:%02ld\033[0m", s / 3600, s / 60 % 60, s % 60);
    snprintf(right[3], 96, "\033[1;36mHarts: \033[0m\033[1m%d\033[0m", ncpu);
    /* left column: hart bars, then Mem and Dsk */
    char membuf[1024];
    struct statvfs st;
    read_file("/proc/meminfo", membuf, sizeof membuf);
    long tot = field(membuf, "MemTotal:"), fr = field(membuf, "MemFree:");
    int nleft = ncpu + 2, nlines = nleft > 4 ? nleft : 4;
    for (line = 0; line < nlines; line++) {
        printf(" ");
        if (line < ncpu) {
            char lab[8];
            snprintf(lab, sizeof lab, "%3d", line);
            snprintf(txt, sizeof txt, "%ld.%ld%%", (cu[line] + cs[line]) / 10, (cu[line] + cs[line]) % 10);
            bar(lab, cu[line], cs[line], half, txt);
        } else if (line == ncpu) {
            char a[16], b[16];
            human(tot - fr, a, sizeof a);             /* meminfo is in trytes (bytes) */
            human(tot, b, sizeof b);
            snprintf(txt, sizeof txt, "%s/%s", a, b);
            bar("Mem", tot ? (tot - fr) * 1000 / tot : 0, 0, half, txt);
        } else if (line == ncpu + 1 && statvfs("/", &st) == 0 && st.f_blocks) {
            long used = st.f_blocks - st.f_bfree;
            char a[16], b[16];
            human(used * st.f_bsize, a, sizeof a);
            human(st.f_blocks * st.f_bsize, b, sizeof b);
            snprintf(txt, sizeof txt, "%s/%s", a, b);
            bar("Dsk", used * 1000 / st.f_blocks, 0, half, txt);
        } else printf("%*s", half, "");
        if (line < 4) printf("   %s", right[line]);
        printf("\033[K\n");
    }
    return nlines;
}

static int cmp(const void *x, const void *y)
{
    const struct row *a = x, *b = y;
    long ka = sortkey == 0 ? a->pct : sortkey == 1 ? a->pages : a->ticks;
    long kb = sortkey == 0 ? b->pct : sortkey == 1 ? b->pages : b->ticks;
    if (ka != kb) return kb > ka ? 1 : -1;
    return a->pid > b->pid ? 1 : -1;
}

static void collect(long dt)
{
    struct procinfo pi;
    char buf[256], path[64];
    nrows = 0;
    for (int i = 0; ; i++) {
        slots(i + 1);
        if (procinfo(i, &pi) < 0) break;            /* past the last slot */
        if (!pi.state) { last_pid[i] = 0; continue; }
        struct row *r = &rows_[nrows++];
        long d = last_pid[i] == pi.pid ? pi.cputicks - last_ticks[i] : 0;
        last_pid[i] = pi.pid;
        last_ticks[i] = pi.cputicks;
        r->pid = pi.pid;
        r->ppid = pi.ppid;
        r->state = pi.state;
        r->pages = pi.pages;
        r->ticks = pi.cputicks;
        r->pct = d * TICK_MS * 1000 / dt;      /* tenths of a percent */
        strncpy(r->name, pi.name, 15);
        r->name[15] = 0;
        snprintf(path, sizeof path, "/proc/%ld/status", pi.pid);
        read_file(path, buf, sizeof buf);
        r->uid = field(buf, "Uid:");
    }
    qsort(rows_, nrows, sizeof rows_[0], cmp);
}

static void draw(long dt, long memtotal)
{
    long pagesz = sysconf(_SC_PAGESIZE);
    printf("\033[H");
    int used = header(dt) + 1;
    printf("\033[K\n");
    printf("\033[30;42m  PID USER      S  CPU%%  MEM%%  RES k" U "    TIME+  Command%*s\033[0m\033[K\n",
           cols - 58 > 0 ? cols - 58 : 0, "");
    used += 1;
    if (sel >= nrows) sel = nrows - 1;
    if (sel < 0) sel = 0;
    for (int k = 0; k < nrows && used < rows - 1; k++, used++) {
        struct row *r = &rows_[k];
        long cs = r->ticks * TICK_MS / 10;           /* hundredths */
        long mem = memtotal ? r->pages * pagesz * 1000 / memtotal : 0;   /* tenths of a % */
        char cmd[200], path[64];
        snprintf(path, sizeof path, "/proc/%ld/cmdline", r->pid);
        read_file(path, cmd, sizeof cmd);
        char *nl = strchr(cmd, '\n');
        if (nl) *nl = 0;
        if (!cmd[0]) snprintf(cmd, sizeof cmd, "[%s]", r->name);
        int room = cols - 55;
        if (room < 8) room = 8;
        int run = r->state == 1 || r->state == 2;
        if (k == sel) printf("\033[30;46m");
        printf("%5ld %-9s ", r->pid, user_of(r->uid));
        if (k != sel && run) printf("\033[1;32m");
        printf("%c", states[r->state]);
        if (k != sel && run) printf(RESET);
        printf(" %3ld.%ld %3ld.%ld %8.1f %3ld:%02ld.%02ld  ",
               r->pct / 10, r->pct % 10, mem / 10, mem % 10, r->pages * pagesz / 1000.0,
               cs / 6000, cs / 100 % 60, cs % 100);
        if (k != sel) printf(r->uid == 0 ? "\033[1m" : "\033[0m");
        printf("%.*s", room, cmd);
        printf(RESET "\033[K\n");
    }
    printf("\033[J\033[%d;1H", rows);
    char *keys[][2] = { {"F6", "SortBy"}, {"F9", "Kill"}, {"F10", "Quit"} };
    for (int i = 0; i < 3; i++) printf("\033[0m%s\033[30;46m%-7s", keys[i][0], keys[i][1]);
    printf("\033[0m  sorted by %s%s", sortname[sortkey],
           killarmed >= 0 ? "   \033[1;31mK again: SIGKILL\033[0m" : "");
    printf("\033[K");
    fflush(stdout);
}

/* one key, with ESC sequences for arrows and F-keys; 0 when none came */
static int key(void)
{
    char c = 0, s[8];
    if (read(0, &c, 1) != 1) return 0;
    if (c != 27) return c;
    int n = 0;
    while (n < 6 && read(0, &s[n], 1) == 1) {
        n++;
        if (s[n - 1] == '~' || (n >= 2 && s[n - 1] >= 'A' && s[n - 1] <= 'Z')) break;
    }
    s[n] = 0;
    if (!strcmp(s, "[A")) return 'k';
    if (!strcmp(s, "[B")) return 'j';
    if (!strcmp(s, "[17~")) return 's';                 /* F6 */
    if (!strcmp(s, "[20~")) return 'K';                 /* F9 */
    if (!strcmp(s, "[21~")) return 'q';                 /* F10 */
    return 0;
}

int main(int argc, char **argv)
{
    struct termios raw;
    int rounds = 0;
    (void)argc;
    (void)argv;
    tty = tcgetattr(0, &old) == 0;
    if (tty) {
        raw = old;
        raw.c_lflag &= ~(ICANON | ECHO);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 15;                  /* refresh every 1.5 s */
        tcsetattr(0, TCSANOW, &raw);
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    static char frame[16384];
    setvbuf(stdout, frame, _IOFBF, sizeof frame);       /* one write per frame */
    printf("\033[?1049h\033[?25l\033[H\033[2J");        /* alternate screen */
    long t_last = uptime();
    for (;;) {
        struct winsize ws;
        if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) { rows = ws.ws_row; cols = ws.ws_col; }
        long now = uptime(), dt = now - t_last;
        if (dt <= 0) dt = 1;
        t_last = now;
        char mb[1024];
        read_file("/proc/meminfo", mb, sizeof mb);
        collect(dt);
        draw(dt, field(mb, "MemTotal:"));
        int c = key();
        if (c == 'q' || c == 3) break;
        if (c == 'j') sel++;
        if (c == 'k') sel--;
        if (c == 'P') sortkey = 0;
        if (c == 'M') sortkey = 1;
        if (c == 'T') sortkey = 2;
        if (c == 's') sortkey = (sortkey + 1) % 3;
        if (c == 'K' && sel < nrows) {
            long pid = rows_[sel].pid;
            kill(pid, killarmed == pid ? SIGKILL : SIGTERM);
            killarmed = killarmed == pid ? -1 : pid;
        } else if (c) killarmed = -1;
        if (!tty) { if (++rounds >= 2) break; msleep(1000); }
    }
    restore();
    return 0;
}
