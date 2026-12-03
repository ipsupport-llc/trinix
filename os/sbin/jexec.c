/* jexec [-l] [-u user | -U user] jail [command [arg ...]] - run a
 * command in a jail (jail(8)): by its name or jid. -u takes the user
 * from the host's accounts, -U from the jail's; with neither, the
 * command runs as the caller (root). -l: a clean environment and the
 * user's home, as a login. With no command, the user's shell. */
#include <sys/jail.h>
#include <sys/resource.h>
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int usage(void)
{
    fprintf(stderr, "usage: jexec [-l] [-u user | -U user] jail [command [arg ...]]\n");
    return 2;
}

/* a jail by name or jid: its jid, or 0 */
static int find(char *s)
{
    struct jailinfo ji;
    char *end;
    long n = strtol(s, &end, 10);
    if (*s && !*end) return jail_get((int)n, 0, &ji) > 0 ? (int)n : 0;
    for (int jid = 1; (jid = jail_get(jid, 1, &ji)) > 0; jid++)
        if (!strcmp(ji.name, s)) return jid;
    return 0;
}

static int become(struct passwd *pw)
{
    return setgid(pw->pw_gid) == 0 && setuid(pw->pw_uid) == 0;
}

int main(int argc, char **argv)
{
    int i = 1, login = 0;
    char *huser = 0, *juser = 0;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-l")) login = 1;
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) huser = argv[++i];
        else if (!strcmp(argv[i], "-U") && i + 1 < argc) juser = argv[++i];
        else return usage();
    }
    if (i >= argc || (huser && juser)) return usage();
    int jid = find(argv[i++]);
    if (!jid) { fprintf(stderr, "jexec: %s: no such jail\n", argv[i - 1]); return 1; }
    struct passwd hpw;
    if (huser) {                                   /* before entering: the host's accounts */
        struct passwd *p = getpwnam(huser);
        if (!p) { fprintf(stderr, "jexec: %s: no such user on the host\n", huser); return 1; }
        hpw = *p;
        hpw.pw_dir = strdup(p->pw_dir);
        hpw.pw_shell = strdup(p->pw_shell);
        hpw.pw_name = strdup(p->pw_name);
    }
    struct rlimit rl;                              /* nothing of the host's stays open */
    long max = getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_max > 0 && rl.rlim_max <= 65536 ? (long)rl.rlim_max : 65536;
    for (long fd = 3; fd < max; fd++) close((int)fd);
    if (jail_attach(jid) < 0) { fprintf(stderr, "jexec: jail_attach: %s\n", strerror(errno)); return 1; }
    struct passwd *pw = 0;
    if (huser) pw = &hpw;
    else if (juser && !(pw = getpwnam(juser))) { fprintf(stderr, "jexec: %s: no such user in the jail\n", juser); return 1; }
    if (pw && !become(pw)) { fprintf(stderr, "jexec: cannot become %s: %s\n", pw->pw_name, strerror(errno)); return 1; }
    if (!pw) pw = getpwuid(getuid());
    char *shell = pw && pw->pw_shell && pw->pw_shell[0] ? pw->pw_shell : "/bin/sh";
    char *home = pw && pw->pw_dir && pw->pw_dir[0] ? pw->pw_dir : "/";
    if (login) {
        char *term = getenv("TERM");
        clearenv();
        setenv("HOME", home, 1);
        setenv("SHELL", shell, 1);
        setenv("USER", pw ? pw->pw_name : "root", 1);
        setenv("PATH", "/bin:/sbin:/pkg/bin", 1);
        if (term) setenv("TERM", term, 1);
    }
    if (chdir(login ? home : "/") < 0) chdir("/");
    if (i < argc) {
        execvp(argv[i], argv + i);
        fprintf(stderr, "jexec: %s: %s\n", argv[i], strerror(errno));
        return 127;
    }
    char *av[] = { shell, login ? "-l" : 0, 0 };
    execv(shell, av);
    fprintf(stderr, "jexec: %s: %s\n", shell, strerror(errno));
    return 127;
}
