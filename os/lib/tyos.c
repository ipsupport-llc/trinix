/* tyos.c - Tryton's os, os.path and shutil (os/include/tryton.h,
 * docs/TRYTON-LIB.md) over libc's system calls. Errors raise the OSError
 * subclass for the errno with CPython's text ("[Errno 2] No such file
 * or directory: 'x'", "... 'a' -> 'b'" for two paths); the numbers are
 * trinix's (Linux's). os.environ is a dict[str, str] made from environ
 * once; os.environ[k] = v and del os.environ[k] also change the
 * process's environment, which subprocess passes on. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <tryton.h>
#include <tytext.h>

static void oserr(char *path) { ty_raise(ty_oserror(errno, path)); }

static char *copy(char *s, long n)
{
    char *p = ty_gcleaf(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

TyList *ty_listdir(char *path)
{
    DIR *d = opendir(path);
    if (!d) oserr(path);
    TyList *l = ty_lnew(0);
    struct dirent *e;
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            ty_lappend(l, (long)copy(e->d_name, strlen(e->d_name)));
    closedir(d);
#ifndef __trivm__
    for (long i = 0; i < l->len; i++) ty_textcheck((char *)l->v[i]);
#endif
    return l;
}

long ty_mkdir(char *path, long mode)
{
    if (mkdir(path, mode) < 0) oserr(path);
    return 0;
}

long ty_pathis(char *path, long what)
{
    struct stat st;
    if ((what == 3 ? lstat(path, &st) : stat(path, &st)) < 0) return 0;
    if (what == 1) return S_ISDIR(st.st_mode);
    if (what == 2) return S_ISREG(st.st_mode);
    if (what == 3) return S_ISLNK(st.st_mode);
    return 1;
}

/* os.path.split(p): (head, tail), head without trailing slashes unless
 * it is all slashes */
TyList *ty_psplit(char *p)
{
    char *s = strrchr(p, '/');
    long i = s ? s - p + 1 : 0, h = i;
    while (h > 0 && p[h - 1] == '/') h--;
    if (!h) h = i;
    return ty_lit(2, (long)copy(p, h), (long)copy(p + i, strlen(p + i)));
}

char *ty_dirname(char *p) { return (char *)ty_psplit(p)->v[0]; }

char *ty_basename(char *p)
{
    char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

TyList *ty_splitext(char *p)
{
    char *sep = strrchr(p, '/'), *dot = strrchr(p, '.');
    long n = strlen(p);
    if (dot && (!sep || dot > sep))
        for (char *f = sep ? sep + 1 : p; f < dot; f++)
            if (*f != '.') return ty_lit(2, (long)copy(p, dot - p), (long)copy(dot, n - (dot - p)));
    return ty_lit(2, (long)p, (long)"");
}

/* os.path.join(a, b, ...): n parts */
char *ty_pjoin(long n, ...)
{
    va_list ap;
    char *r = "";
    va_start(ap, n);
    for (long i = 0; i < n; i++) {
        char *s = va_arg(ap, char *);
        if (i == 0 || *s == '/') r = s;
        else if (!*r || r[strlen(r) - 1] == '/') r = ty_scat(r, s);
        else r = ty_scatn(3, r, "/", s);
    }
    va_end(ap);
    return r;
}

/* os.makedirs(name, mode, exist_ok), as CPython's */
long ty_makedirs(char *path, long mode, long exist_ok)
{
    TyList *ht = ty_psplit(path);
    char *head = (char *)ht->v[0], *tail = (char *)ht->v[1];
    if (!*tail) {
        ht = ty_psplit(head);
        head = (char *)ht->v[0];
        tail = (char *)ht->v[1];
    }
    if (*head && *tail && !ty_pathis(head, 0)) {
        TyTry t;
        ty_push(&t);
        if (!setjmp(t.jb)) {
            ty_makedirs(head, mode, exist_ok);
            ty_pop(&t);
        } else if (!ty_isa(ty_cur, "FileExistsError")) ty_raise(ty_cur);
        if (!strcmp(tail, ".")) return 0;
    }
    if (mkdir(path, mode) < 0) {
        int e = errno;
        if (!exist_ok || !ty_pathis(path, 1)) ty_raise(ty_oserror(e, path));
    }
    return 0;
}

long ty_remove(char *path) { if (unlink(path) < 0) oserr(path); return 0; }
long ty_rmdir(char *path) { if (rmdir(path) < 0) oserr(path); return 0; }

long ty_rename(char *a, char *b)
{
    if (rename(a, b) < 0) ty_raise(ty_oserror2(errno, a, b));
    return 0;
}

long ty_symlink(char *target, char *path)
{
    if (symlink(target, path) < 0) ty_raise(ty_oserror2(errno, target, path));
    return 0;
}

char *ty_readlink(char *path)
{
    char buf[1024];
    long n = readlink(path, buf, sizeof buf);
    if (n < 0) oserr(path);
    return copy(buf, n);
}

long ty_chmod(char *path, long mode)
{
    if (chmod(path, mode) < 0) oserr(path);
    return 0;
}

TyStat *ty_stat(char *path, long follow)
{
    struct stat st;
    if ((follow ? stat(path, &st) : lstat(path, &st)) < 0) oserr(path);
    TyStat *s = ty_gcleaf(sizeof(TyStat));
    s->mode = st.st_mode;
    s->size = st.st_size;
    s->mtime = st.st_mtime;
    s->uid = st.st_uid;
    s->gid = st.st_gid;
    s->nlink = st.st_nlink;
    s->ino = st.st_ino;
    return s;
}

long ty_getsize(char *path) { return ty_stat(path, 1)->size; }

char *ty_getcwd(void)
{
    char buf[1024];
    if (!getcwd(buf, sizeof buf)) oserr(0);
    return copy(buf, strlen(buf));
}

long ty_chdir(char *path) { if (chdir(path) < 0) oserr(path); return 0; }
long ty_getpid(void) { return getpid(); }

/* ---- the environment ---- */
static TyDict *env;             /* bss: a root */

TyDict *ty_environ(void)
{
    if (env) return env;
    env = ty_dnew("Dss");
    for (char **e = environ; e && *e; e++) {
        char *eq = strchr(*e, '=');
        if (eq) ty_dset(env, (long)copy(*e, eq - *e), (long)copy(eq + 1, strlen(eq + 1)));
    }
    return env;
}

char *ty_getenv(char *k, char *dflt) { return (char *)ty_dgetd(ty_environ(), (long)k, (long)dflt); }

long ty_setenv(char *k, char *v)
{
    ty_dset(ty_environ(), (long)k, (long)v);
    if (setenv(k, v, 1) < 0) oserr(0);
    return 0;
}

long ty_unsetenv(char *k)
{
    ty_ddel(ty_environ(), (long)k);
    unsetenv(k);
    return 0;
}

/* ---- shutil ---- */
long ty_rmtree(char *path)
{
    struct stat st;
    if (lstat(path, &st) < 0) oserr(path);
    if (S_ISLNK(st.st_mode)) ty_raise(ty_exarg("OSError", (long)"Cannot call rmtree on a symbolic link", "s"));
    if (!S_ISDIR(st.st_mode)) ty_raise(ty_oserror(ENOTDIR, path));
    TyList *l = ty_listdir(path);
    for (long i = 0; i < l->len; i++) {
        char *p = ty_pjoin(2, path, (char *)l->v[i]);
        if (lstat(p, &st) < 0) oserr(p);
        if (S_ISDIR(st.st_mode)) ty_rmtree(p);
        else if (unlink(p) < 0) oserr(p);
    }
    if (rmdir(path) < 0) oserr(path);
    return 0;
}

/* shutil.copyfile: the trytes as they are */
char *ty_copyfile(char *src, char *dst)
{
    char buf[729];
    FILE *in = fopen(src, "r");
    if (!in) oserr(src);
    if (ty_pathis(src, 1)) { fclose(in); ty_raise(ty_oserror(EISDIR, src)); }
    FILE *out = fopen(dst, "w");
    if (!out) { int e = errno; fclose(in); ty_raise(ty_oserror(e, dst)); }
    long n;
    while ((n = (long)fread(buf, 1, sizeof buf, in)) > 0)
        if ((long)fwrite(buf, 1, n, out) != n) break;
    int bad = ferror(in) || ferror(out);
    int e = errno;
    fclose(in);
    if (fclose(out) || bad) ty_raise(ty_oserror(e ? e : EIO, dst));
    return dst;
}

/* shutil.disk_usage(path): (total, used, free) in trytes */
TyList *ty_diskusage(char *path)
{
    struct statvfs st;
    if (statvfs(path, &st) < 0) ty_raise(ty_oserror(errno, path));
    long b = (long)st.f_frsize;
    return ty_lit(3, (long)st.f_blocks * b, (long)(st.f_blocks - st.f_bfree) * b, (long)st.f_bavail * b);
}
