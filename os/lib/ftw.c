/* ftw.c - <ftw.h>: ftw and nftw. The path grows in one buffer as the
 * walk goes down; a directory's names are read into a list and the
 * directory closed before its entries are visited. With FTW_CHDIR the
 * walk changes to a directory by its path from the directory it started
 * in (there is no fchdir), and looks at an object by its name in it. */
#include <ftw.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

#define PATHMAX 1024

struct walk {
    char path[PATHMAX];
    char start[PATHMAX];                /* FTW_CHDIR: where the walk began */
    int flags;
    long dev;
    int (*fn)(const char *, const struct stat *, int, struct FTW *);
    int (*oldfn)(const char *, const struct stat *, int);   /* ftw's */
};

/* change to the first n characters of the path ("/" for n 0 after a
 * leading '/', the start for an empty one) */
static int go(struct walk *w, long n)
{
    if (chdir(w->start) < 0) return -1;
    if (n <= 0) return w->path[0] == '/' ? chdir("/") : 0;
    char c = w->path[n];
    w->path[n] = 0;
    int r = chdir(w->path);
    w->path[n] = c;
    return r;
}

static int call(struct walk *w, struct stat *st, int type, int base, int level)
{
    struct FTW f;
    if (w->oldfn) return w->oldfn(w->path, st, type == FTW_SLN ? FTW_NS : type);
    f.base = base;
    f.level = level;
    return w->fn(w->path, st, type, &f);
}

/* the names in dir, NUL-separated, ended by an empty one; 0 if it
 * cannot be read */
static char *names(char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    long cap = 256, n = 0;
    char *b = malloc(cap);
    struct dirent *e;
    while (b && (e = readdir(d))) {
        long k = (long)strlen(e->d_name);
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n + k + 2 > cap) {
            char *nb = realloc(b, cap * 2 + k);
            if (!nb) { free(b); b = 0; break; }
            b = nb;
            cap = cap * 2 + k;
        }
        memcpy(b + n, e->d_name, k + 1);
        n += k + 1;
    }
    closedir(d);
    if (b) b[n] = 0;
    else errno = ENOMEM;
    return b;
}

/* the object at w->path, whose name starts at base, len characters in all */
static int walk(struct walk *w, long len, int base, int level)
{
    struct stat st;
    int type, r;
    int phys = (w->flags & FTW_PHYS) != 0;
    char *nm = w->path;                 /* with FTW_CHDIR the walk is in the directory that holds it */
    if ((w->flags & FTW_CHDIR) && w->path[base]) nm = w->path + base;
    memset(&st, 0, sizeof st);
    if ((phys ? lstat(nm, &st) : stat(nm, &st)) < 0) {
        if (!phys && lstat(nm, &st) == 0 && S_ISLNK(st.st_mode)) type = FTW_SLN;
        else if (level == 0) return -1;            /* the first path: an error, not a report */
        else type = FTW_NS;
    } else type = S_ISDIR(st.st_mode) ? FTW_D : S_ISLNK(st.st_mode) ? FTW_SL : FTW_F;
    if (level == 0) w->dev = st.st_dev;
    else if ((w->flags & FTW_MOUNT) && type != FTW_NS && st.st_dev != w->dev) return 0;
    if (type != FTW_D) return call(w, &st, type, base, level);

    char *list = names(nm);
    if (!list) {
        if (errno == ENOMEM) return -1;
        return call(w, &st, FTW_DNR, base, level);
    }
    if (!(w->flags & FTW_DEPTH) && (r = call(w, &st, FTW_D, base, level)) != 0) { free(list); return r; }
    if ((w->flags & FTW_CHDIR) && go(w, len) < 0) { free(list); return -1; }
    r = 0;
    for (char *s = list; *s && !r; s += strlen(s) + 1) {
        long k = (long)strlen(s), sep = len > 0 && w->path[len - 1] != '/';
        if (len + sep + k + 1 > PATHMAX) { errno = ENAMETOOLONG; r = -1; break; }
        if (sep) w->path[len] = '/';
        memcpy(w->path + len + sep, s, k + 1);
        r = walk(w, len + sep + k, (int)(len + sep), level + 1);
        w->path[len] = 0;
    }
    free(list);
    if ((w->flags & FTW_CHDIR) && go(w, base > 1 ? base - 1 : base) < 0 && !r) r = -1;   /* back to the parent */
    if (!r && (w->flags & FTW_DEPTH)) r = call(w, &st, FTW_DP, base, level);
    return r;
}

static int start(struct walk *w, const char *path)
{
    long n = (long)strlen(path);
    if (n == 0) { errno = ENOENT; return -1; }
    if (n >= PATHMAX) { errno = ENAMETOOLONG; return -1; }
    memcpy(w->path, path, n + 1);
    while (n > 1 && w->path[n - 1] == '/') w->path[--n] = 0;   /* "dir/" names dir */
    int base = (int)n;
    while (base > 0 && w->path[base - 1] != '/') base--;
    if ((w->flags & FTW_CHDIR) && !getcwd(w->start, PATHMAX)) return -1;
    if ((w->flags & FTW_CHDIR) && go(w, base > 1 ? base - 1 : base) < 0) return -1;
    int r = walk(w, n, base, 0);
    if (w->flags & FTW_CHDIR) chdir(w->start);   /* where the caller was */
    return r;
}

int nftw(const char *path, int (*fn)(const char *, const struct stat *, int, struct FTW *), int nopenfd, int flags)
{
    struct walk *w = malloc(sizeof *w);
    (void)nopenfd;
    if (!w) { errno = ENOMEM; return -1; }
    w->flags = flags;
    w->fn = fn;
    w->oldfn = 0;
    int r = start(w, path);
    free(w);
    return r;
}

int ftw(const char *path, int (*fn)(const char *, const struct stat *, int), int nopenfd)
{
    struct walk *w = malloc(sizeof *w);
    (void)nopenfd;
    if (!w) { errno = ENOMEM; return -1; }
    w->flags = 0;
    w->fn = 0;
    w->oldfn = fn;
    int r = start(w, path);
    free(w);
    return r;
}
