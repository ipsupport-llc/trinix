/* login - ask for a user name and password, then start the user's
 * shell. /etc/autologin (a user name) skips the questions. The session
 * gets a login record (<utmpx.h>) that who shows; init marks it dead
 * when the shell exits. */
#include <stdio.h>
#include <syslog.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <pwd.h>
#include <sys/time.h>
#include <utmpx.h>

static int readline(char *buf, int n, int echo)
{
    struct termios old, t;
    int tty = tcgetattr(0, &old) == 0;
    if (tty && !echo) { t = old; t.c_lflag &= ~ECHO; tcsetattr(0, TCSANOW, &t); }
    char *r = fgets(buf, n, stdin);
    if (tty && !echo) { tcsetattr(0, TCSANOW, &old); printf("\n"); }
    if (!r) return -1;
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    return 0;
}

/* the USER_PROCESS record of this terminal: this process becomes the shell */
static void record(struct passwd *p)
{
    struct utmpx u;
    char *t = ttyname(0);
    size_t n;
    if (!t) return;
    if (!strncmp(t, "/dev/", 5)) t += 5;
    memset(&u, 0, sizeof u);
    strncpy(u.ut_line, t, sizeof u.ut_line - 1);
    n = strlen(u.ut_line);                 /* ut_id: the line's last 4, as dropbear's */
    strncpy(u.ut_id, u.ut_line + (n > sizeof u.ut_id ? n - sizeof u.ut_id : 0), sizeof u.ut_id);
    strncpy(u.ut_user, p->pw_name, sizeof u.ut_user - 1);
    u.ut_type = USER_PROCESS;
    u.ut_pid = getpid();
    gettimeofday(&u.ut_tv, 0);
    pututxline(&u);
    endutxent();
}

static void start(struct passwd *p)
{
    char shell[128], arg0[130];
    record(p);
    openlog("login", LOG_PID, LOG_AUTH);
    syslog(LOG_NOTICE, "%s logged in (uid %d)", p->pw_name, (int)p->pw_uid);
    if (setgid(p->pw_gid) < 0 || setuid(p->pw_uid) < 0) { perror("login: setuid"); exit(1); }
    if (chdir(p->pw_dir) < 0) chdir("/");
    setenv("HOME", p->pw_dir, 1);
    setenv("USER", p->pw_name, 1);
    setenv("LOGNAME", p->pw_name, 1);
    setenv("SHELL", p->pw_shell, 1);
    strncpy(shell, p->pw_shell[0] ? p->pw_shell : "/bin/sh", 127);
    shell[127] = 0;
    char *b = strrchr(shell, '/');
    snprintf(arg0, sizeof arg0, "-%s", b ? b + 1 : shell);
    char *argv[2];
    argv[0] = arg0;
    argv[1] = 0;
    execv(shell, argv);
    perror(shell);
    exit(1);
}

int main(void)
{
    char name[64], pass[128], host[64];
    FILE *f = fopen("/etc/autologin", "r");
    if (f) {
        if (fgets(name, sizeof name, f)) {
            char *nl = strchr(name, '\n');
            if (nl) *nl = 0;
            fclose(f);
            struct passwd *p = getpwnam(name);
            if (p) start(p);
        } else fclose(f);
    }
    gethostname(host, sizeof host);
    for (int tries = 0; tries < 5; tries++) {
        printf("\n%s login: ", host);
        fflush(stdout);
        if (readline(name, sizeof name, 1) < 0) exit(0);
        if (!name[0]) continue;
        struct passwd *p = getpwnam(name);
        int ok = p != 0;
        if (!p || p->pw_passwd[0]) {
            printf("Password: ");
            fflush(stdout);
            if (readline(pass, sizeof pass, 0) < 0) exit(0);
            if (p && strcmp(crypt(pass, p->pw_passwd), p->pw_passwd)) ok = 0;
        }
        if (ok) start(p);
        openlog("login", LOG_PID, LOG_AUTH);
        syslog(LOG_WARNING, "failed login for %s", name);
        msleep(500);
        printf("Login incorrect\n");
    }
    return 1;
}
