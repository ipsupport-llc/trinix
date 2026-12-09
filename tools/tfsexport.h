/* tfsexport.h - tfs export IMG /DIR HOSTDIR: everything below /DIR
 * (its links not followed) into the host's HOSTDIR, and a line for each
 * entry on stdout, sorted by path:
 *
 *     d MODE UID GID 0 PATH             a directory
 *     f MODE UID GID SIZE PATH          a file, SIZE in the disk's units
 *     l MODE UID GID SIZE PATH TARGET   a symbolic link
 *
 * MODE in octal, PATH relative to /DIR. A file goes to the host in its
 * byte view: on trivm's TFS <tbytes.h>'s mapping of its trytes (tb_enc,
 * as `tfs tbytes` gives a host file), on the binary TFS its bytes. The
 * base set of an update is made from it (pkg/mkbase.py: tree A and
 * /boot of a new image, docs/PKG.md "The base set"). Host only; shared
 * by tfs.c and tfs8.c, which include it after tfscore.h. */
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32                     /* the emulator's `trivm tfs` on Windows: no links there */
#include <direct.h>
#define mkdir(p, m) _mkdir(p)
static int symlink(const char *t, const char *h) { (void)t; (void)h; errno = ENOSYS; return -1; }
#endif

static void export_put(FILE *o, long u)
{
#ifdef TFS8
    putc((int)u, o);
#else
    unsigned char b[4];
    fwrite(b, 1, (size_t)tb_enc(u, b), o);
#endif
}

struct xent { char name[NAMELEN + 1]; long inum; };

static int xent_cmp(const void *a, const void *b)
{
    return strcmp(((const struct xent *)a)->name, ((const struct xent *)b)->name);
}

static void export_dir(long dir, const char *rel, const char *host)
{
    long ino[27], e[DIRENT], n = 0;
    iread(dir, ino);
    struct xent *v = malloc((size_t)(ino[I_SIZE] / DIRENT + 1) * sizeof *v);
    for (long off = 0; off < ino[I_SIZE]; off += DIRENT) {
        readi(dir, off, e, DIRENT);
        long c = DENT_INUM(e);
        int k;
        if (!c) continue;
        for (k = 0; k < NAMELEN && e[WU + k]; k++) {
            if (e[WU + k] <= ' ' || e[WU + k] > '~') die("a name that is not plain ASCII below", rel);
            v[n].name[k] = (char)e[WU + k];
        }
        v[n].name[k] = 0;
        if (!strcmp(v[n].name, ".") || !strcmp(v[n].name, "..")) continue;
        v[n++].inum = c;
    }
    qsort(v, (size_t)n, sizeof *v, xent_cmp);
    for (long i = 0; i < n; i++) {
        char r[1024], h[2048];
        long ci[27];
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", v[i].name);
        snprintf(h, sizeof h, "%s/%s", host, r);
        iread(v[i].inum, ci);
        long sz = ci[I_SIZE];
        long *d = malloc((size_t)(sz + 1) * sizeof(long));
        if (ci[I_TYPE] == T_DIR) {
            printf("d %lo %ld %ld 0 %s\n", ci[I_MODE], ci[I_UID], ci[I_GID], r);
            if (mkdir(h, 0755) && errno != EEXIST) die("cannot make the directory", h);
            export_dir(v[i].inum, r, host);
        } else if (ci[I_TYPE] == T_FILE) {
            FILE *o = fopen(h, "wb");
            if (!o) die("cannot write", h);
            readi(v[i].inum, 0, d, sz);
            for (long j = 0; j < sz; j++) export_put(o, d[j]);
            if (fclose(o)) die("cannot write", h);
            printf("f %lo %ld %ld %ld %s\n", ci[I_MODE], ci[I_UID], ci[I_GID], sz, r);
        } else if (ci[I_TYPE] == T_SYMLINK) {
            char t[TFS_PATH];
            if (sz <= 0 || sz >= (long)sizeof t) die("a bad symbolic link", r);
            readi(v[i].inum, 0, d, sz);
            for (long j = 0; j < sz; j++) t[j] = (char)d[j];
            t[sz] = 0;
            if (symlink(t, h)) die("cannot make the link", h);
            printf("l %lo %ld %ld %ld %s %s\n", ci[I_MODE], ci[I_UID], ci[I_GID], sz, r, t);
        } else die("not a file, directory or link", r);
        free(d);
    }
    free(v);
}

static void cmd_export(const char *path, const char *host)
{
    long inum = namei(path), ino[27];
    if (!inum) die("not found", path);
    iread(inum, ino);
    if (ino[I_TYPE] != T_DIR) die("not a directory", path);
    if (mkdir(host, 0755) && errno != EEXIST) die("cannot make the directory", host);
    export_dir(inum, "", host);
    if (fflush(stdout)) die("cannot write", "stdout");
}
