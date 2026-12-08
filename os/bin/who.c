/* who - who is logged in, from the login records (<utmpx.h>, docs/OS.md
 * "Login records"), as POSIX says:
 *
 *   who [-mTu] [-abdHlpqrst] [FILE]   who am i
 *
 * The default (-s) shows each user's name, terminal, login time and,
 * for a remote session, where from. -a is -bdlprtTu; -b the boot time;
 * -d sessions that ended; -H a heading; -l lines waiting for a login
 * and -p processes init started (trinix writes neither); -m (or "am
 * i") only this terminal; -q the names and how many; -r and -t the run
 * level and clock changes (not recorded); -T whether the terminal takes
 * messages (+ or -); -u the idle time and the process. FILE is another
 * record file than /var/run/utmpx. Anyone may hand who a FILE: a
 * control character in a name, line or host is printed as `?`, and a
 * line is looked at in /dev only when it names a terminal there (no
 * `.` or `..`, a character device). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/stat.h>
#include <utmpx.h>

static int fd = -1;                     /* FILE, when one is given */
static int opt_b, opt_d, opt_H, opt_l, opt_m, opt_p, opt_q, opt_r, opt_t, opt_T, opt_u, opt_user;

static struct utmpx *next(void)
{
    static struct utmpx r;
    if (fd < 0) return getutxent();
    return read(fd, &r, sizeof r) == sizeof r ? &r : 0;
}

/* a fixed-size field as a string, its control characters (which
 * could drive the terminal) as ? */
static char *field(char *buf, const char *f, int n)
{
    memcpy(buf, f, n);
    buf[n] = 0;
    for (int i = 0; buf[i]; i++) {
        long c = buf[i];
        int bad = (c >= 0 && c < 32) || c == 127;
#ifdef __trivm__
        bad |= c < 0 || (c >= 128 && c < 160);   /* a char is a code point: C1 too */
#endif
        if (bad) buf[i] = '?';
    }
    return buf;
}

/* is ut_line a terminal's name under /dev: no empty, . or .. part */
static int termname(char *l)
{
    if (!*l || *l == '/') return 0;
    for (char *p = l; *p; ) {
        char *e = strchr(p, '/');
        long n = e ? e - p : (long)strlen(p);
        if (n == 0 || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return 0;
        p += n + (e != 0);
    }
    return 1;
}

static void when(char *buf, int n, struct utmpx *u)
{
    time_t t = u->ut_tv.tv_sec;
    struct tm *tm = localtime(&t);
    if (!tm || !strftime(buf, n, "%b %e %H:%M", tm)) strcpy(buf, "?");
}

/* -T: + if the terminal is writable by others (mesg y), - if not */
static char state(struct utmpx *u, struct stat *st, int *ok)
{
    char path[UT_LINESIZE + 8], line[UT_LINESIZE + 1];
    memcpy(line, u->ut_line, UT_LINESIZE);
    line[UT_LINESIZE] = 0;
    snprintf(path, sizeof path, "/dev/%s", line);
    *ok = termname(line) && stat(path, st) == 0 && S_ISCHR(st->st_mode);
    if (!*ok) return '?';
    return st->st_mode & 022 ? '+' : '-';
}

static void show(struct utmpx *u, char *name, char *line)
{
    char t[64], user[UT_NAMESIZE + 1], ln[UT_LINESIZE + 1], host[UT_HOSTSIZE + 1];
    struct stat st;
    int ok;
    char s = state(u, &st, &ok);
    when(t, sizeof t, u);
    printf("%-8s ", name ? name : field(user, u->ut_user, UT_NAMESIZE));
    if (opt_T) printf("%c ", name ? ' ' : s);
    printf("%-12s %s", line ? line : field(ln, u->ut_line, UT_LINESIZE), t);
    if (opt_u && !name) {
        long idle = ok ? (long)(time(0) - st.st_atime) : -1;
        if (idle < 0) printf("    ?  ");
        else if (idle < 60) printf("   .   ");
        else if (idle >= 86400) printf("  old  ");
        else printf("  %02ld:%02ld", idle / 3600, idle / 60 % 60);
        printf(" %6ld", (long)u->ut_pid);
    }
    field(host, u->ut_host, UT_HOSTSIZE);
    if (host[0] && !name) printf(" (%s)", host);
    printf("\n");
}

static void usage(void)
{
    fprintf(stderr, "usage: who [-mTu] [-abdHlpqrst] [FILE]\n       who am i\n");
    exit(2);
}

int main(int argc, char **argv)
{
    struct utmpx *u;
    char me[UT_LINESIZE + 1] = "", buf[UT_NAMESIZE + 1];
    int c, n = 0;

    while ((c = getopt(argc, argv, "abdHlmpqrstTu")) != -1) {
        switch (c) {
        case 'a': opt_b = opt_d = opt_l = opt_p = opt_r = opt_t = opt_T = opt_u = opt_user = 1; break;
        case 'b': opt_b = 1; break;
        case 'd': opt_d = 1; break;
        case 'H': opt_H = 1; break;
        case 'l': opt_l = 1; break;
        case 'm': opt_m = 1; break;
        case 'p': opt_p = 1; break;
        case 'q': opt_q = 1; break;
        case 'r': opt_r = 1; break;
        case 's': opt_user = 1; break;
        case 't': opt_t = 1; break;
        case 'T': opt_T = 1; break;
        case 'u': opt_u = 1; opt_user = 1; break;
        default: usage();
        }
    }
    argc -= optind;
    argv += optind;
    if (argc == 2 && !strcmp(argv[0], "am") && (argv[1][0] == 'i' || argv[1][0] == 'I') && !argv[1][1]) {
        opt_m = 1;                      /* who am i */
        argc = 0;
    }
    if (argc > 1) usage();
    if (argc == 1 && (fd = open(argv[0], O_RDONLY)) < 0) { perror(argv[0]); return 1; }
    if (!(opt_b || opt_d || opt_l || opt_p || opt_r || opt_t)) opt_user = 1;
    if (opt_m) {
        char *t = ttyname(0);
        if (!t) return 1;               /* not on a terminal: nobody to show */
        if (!strncmp(t, "/dev/", 5)) t += 5;
        strncpy(me, t, UT_LINESIZE);
        me[UT_LINESIZE] = 0;
    }
    if (opt_H && !opt_q) printf(opt_u ? "NAME     %sLINE         TIME          IDLE    PID\n" : "NAME     %sLINE         TIME\n",
                                opt_T ? "S " : "");
    while ((u = next())) {
        if (opt_q) {
            if (u->ut_type == USER_PROCESS) { printf("%s%s", n ? " " : "", field(buf, u->ut_user, UT_NAMESIZE)); n++; }
            continue;
        }
        switch (u->ut_type) {
        case USER_PROCESS:
            if (opt_user && (!opt_m || !strncmp(me, u->ut_line, UT_LINESIZE))) show(u, 0, 0);
            break;
        case BOOT_TIME: if (opt_b) show(u, "", "system boot"); break;
        case DEAD_PROCESS: if (opt_d) show(u, 0, 0); break;
        case LOGIN_PROCESS: if (opt_l) show(u, "LOGIN", 0); break;
        case INIT_PROCESS: if (opt_p) show(u, "", 0); break;
        case RUN_LVL: if (opt_r) show(u, "", "run-level"); break;
        case NEW_TIME: case OLD_TIME: if (opt_t) show(u, "", "clock change"); break;
        }
    }
    if (opt_q) printf("%s# users=%d\n", n ? "\n" : "", n);
    if (fd < 0) endutxent();
    return 0;
}
