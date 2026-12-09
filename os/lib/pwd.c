/* pwd.c - /etc/passwd, /etc/shadow, /etc/group, password hashing.
 *
 * The password hash lives in /etc/shadow (root only); /etc/passwd
 * carries "x" in its place. getpwent substitutes the shadow hash for
 * a caller who can read the file (login, su, passwd, dropbear run as
 * root), everyone else sees "x". A passwd field that is not "x" (an
 * old inline hash, "*" or "!") is used as it is. */
#include <sys/jail.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>
#include <shadow.h>
#include <errno.h>

static FILE *pwf;
static char pwline[512];
static struct passwd pw;

void setpwent(void) { if (pwf) rewind(pwf); }
void endpwent(void) { if (pwf) { fclose(pwf); pwf = 0; } }

/* split s at ':' into n fields */
static int fields(char *s, char **f, int n)
{
    int k = 0;
    f[k++] = s;
    for (; *s && k < n; s++)
        if (*s == ':') { *s = 0; f[k++] = s + 1; }
    char *nl = strchr(f[k - 1], '\n');
    if (nl) *nl = 0;
    return k;
}

/* the hash of name from /etc/shadow, or 0 when it is not there or the
 * file cannot be read (a non-root caller) */
static char *shadowhash(char *name)
{
    static char shline[512], shhash[160];
    int n = (int)strlen(name);
    FILE *f = fopen("/etc/shadow", "r");
    if (!f) return 0;
    while (fgets(shline, sizeof shline, f)) {
        if (strncmp(shline, name, n) || shline[n] != ':') continue;
        char *h = shline + n + 1, *e = strchr(h, ':');
        if (!e) { e = strchr(h, '\n'); if (!e) e = h + strlen(h); }
        int l = (int)(e - h);
        if (l >= (int)sizeof shhash) l = sizeof shhash - 1;
        memcpy(shhash, h, l);
        shhash[l] = 0;
        fclose(f);
        return shhash;
    }
    fclose(f);
    return 0;
}

struct passwd *getpwent(void)
{
    char *f[7];
    if (!pwf && !(pwf = fopen("/etc/passwd", "r"))) return 0;
    while (fgets(pwline, sizeof pwline, pwf)) {
        if (pwline[0] == '#' || pwline[0] == '\n') continue;
        if (fields(pwline, f, 7) < 7) continue;
        pw.pw_name = f[0];
        pw.pw_passwd = f[1];
        if (f[1][0] == 'x' && !f[1][1]) {
            char *h = shadowhash(f[0]);
            if (h) pw.pw_passwd = h;
        }
        pw.pw_uid = atol(f[2]);
        pw.pw_gid = atol(f[3]);
        pw.pw_gecos = f[4];
        pw.pw_dir = f[5];
        pw.pw_shell = f[6];
        return &pw;
    }
    return 0;
}

struct passwd *getpwnam(char *name)
{
    struct passwd *p;
    setpwent();
    while ((p = getpwent())) if (!strcmp(p->pw_name, name)) { endpwent(); return p; }
    endpwent();
    return 0;
}

struct passwd *getpwuid(long uid)
{
    struct passwd *p;
    setpwent();
    while ((p = getpwent())) if (p->pw_uid == uid) { endpwent(); return p; }
    endpwent();
    return 0;
}

/* walking /etc/shadow */
static FILE *shf;
static char shline[512];
static struct spwd spw;

void setspent(void) { if (shf) rewind(shf); }
void endspent(void) { if (shf) { fclose(shf); shf = 0; } }

static long shnum(char *s) { return *s ? atol(s) : -1; }

struct spwd *getspent(void)
{
    char *f[9];
    if (!shf && !(shf = fopen("/etc/shadow", "r"))) return 0;
    while (fgets(shline, sizeof shline, shf)) {
        if (shline[0] == '#' || shline[0] == '\n') continue;
        if (fields(shline, f, 9) < 9) continue;
        spw.sp_namp = f[0];
        spw.sp_pwdp = f[1];
        spw.sp_lstchg = shnum(f[2]);
        spw.sp_min = shnum(f[3]);
        spw.sp_max = shnum(f[4]);
        spw.sp_warn = shnum(f[5]);
        spw.sp_inact = shnum(f[6]);
        spw.sp_expire = shnum(f[7]);
        spw.sp_flag = *f[8] ? (unsigned long)atol(f[8]) : 0;
        return &spw;
    }
    return 0;
}

struct spwd *getspnam(char *name)
{
    struct spwd *s;
    setspent();
    while ((s = getspent())) if (!strcmp(s->sp_namp, name)) { endspent(); return s; }
    endspent();
    return 0;
}

static char grline[512];
static struct group gr;
static char *grmem[32];

/* parse the line in grline into gr */
static struct group *grparse(void)
{
    char *fl[4];
    if (fields(grline, fl, 4) < 4) return 0;
    gr.gr_name = fl[0];
    gr.gr_passwd = fl[1];
    gr.gr_gid = atol(fl[2]);
    int n = 0;
    char *m = fl[3];
    while (*m && n < 31) {
        grmem[n++] = m;
        while (*m && *m != ',') m++;
        if (*m) *m++ = 0;
    }
    grmem[n] = 0;
    gr.gr_mem = grmem;
    return &gr;
}

static struct group *grfind(char *name, long gid)
{
    FILE *f = fopen("/etc/group", "r");
    struct group *g;
    if (!f) return 0;
    while (fgets(grline, sizeof grline, f)) {
        char *nl = strchr(grline, '\n');
        if (nl) *nl = 0;
        if (!(g = grparse())) continue;
        if (name ? strcmp(g->gr_name, name) : g->gr_gid != gid) continue;
        fclose(f);
        return g;
    }
    fclose(f);
    return 0;
}

/* walking /etc/group */
static FILE *grf;
void setgrent(void) { if (grf) rewind(grf); }
void endgrent(void) { if (grf) { fclose(grf); grf = 0; } }

struct group *getgrent(void)
{
    if (!grf && !(grf = fopen("/etc/group", "r"))) return 0;
    while (fgets(grline, sizeof grline, grf)) {
        char *nl = strchr(grline, '\n');
        if (nl) *nl = 0;
        struct group *g = grparse();
        if (g) return g;
    }
    return 0;
}

/* Read the account database independently of the process's effective IDs. */
int getgrouplist(const char *user, long gid, long *groups, int *count)
{
    int capacity = *count, n = 1;
    if (capacity > 0) groups[0] = gid;

    FILE *f = fopen("/etc/group", "r");
    if (f) {
        while (fgets(grline, sizeof grline, f)) {
            if (grline[0] == '#') continue;
            struct group *g = grparse();
            if (!g || g->gr_gid == gid) continue;
            for (char **member = g->gr_mem; *member; member++) {
                if (strcmp(*member, user)) continue;
                if (n < capacity) groups[n] = g->gr_gid;
                n++;
                break;
            }
        }
        int failed = ferror(f);
        fclose(f);
        if (failed) return -1;
    } else if (errno != ENOENT) {
        return -1;
    }

    *count = n;
    return capacity < n ? -1 : n;
}

/* the supplementary groups: the caller's gid and every /etc/group entry
 * that lists the user */
int getgroups(int size, long *list)
{
    struct passwd *p = getpwuid(geteuid());
    long gids[32];
    int n = 0;
    gids[n++] = getegid();
    if (p) {
        char name[64];
        strncpy(name, p->pw_name, 63);
        name[63] = 0;
        setgrent();
        struct group *g;
        while ((g = getgrent()) && n < 32) {
            for (char **m = g->gr_mem; *m; m++)
                if (!strcmp(*m, name) && g->gr_gid != gids[0]) { gids[n++] = g->gr_gid; break; }
        }
        endgrent();
    }
    if (size == 0) return n;
    if (size < n) { errno = EINVAL; return -1; }
    for (int i = 0; i < n; i++) list[i] = gids[i];
    return n;
}

struct group *getgrnam(char *name) { return grfind(name, 0); }
struct group *getgrgid(long gid) { return grfind(0, gid); }

/* a jail's own hostname (jail(2)); else the kernel's, else /etc's */
int gethostname(char *buf, long n)
{
    struct jailinfo ji;
    int e = errno;
    if (jail_get(0, 0, &ji) > 0) {
        strncpy(buf, ji.hostname, n);
        if (n > 0) buf[n - 1] = 0;
        return 0;
    }
    errno = e;
    FILE *f = fopen("/proc/sys/kernel/hostname", "r");   /* the kernel's */
    if (!f) f = fopen("/etc/hostname", "r");
    if (!f) { strncpy(buf, "trinix", n); return 0; }
    if (!fgets(buf, (int)n, f)) strncpy(buf, "trinix", n);
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    fclose(f);
    return 0;
}
