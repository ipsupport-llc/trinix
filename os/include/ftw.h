#ifndef _FTW_H
#define _FTW_H
/* <ftw.h> - file tree walks (os/lib/ftw.c). A directory's names are
 * read whole before its entries are visited, so a walk holds no
 * directory open while it calls fn and nopenfd is not needed. The
 * walk stops when fn returns nonzero, and returns that; -1 with errno
 * when the first path cannot be looked at or the walk fails.
 * nftw's flags: FTW_PHYS (do not follow symbolic links: report them as
 * FTW_SL), FTW_MOUNT (stay on the first path's file system), FTW_DEPTH
 * (a directory after its entries, as FTW_DP), FTW_CHDIR (fn runs in
 * the directory that holds the object). Without FTW_PHYS a link whose
 * target is missing is FTW_SLN. */
#include <sys/stat.h>
#define FTW_F   0                       /* a file */
#define FTW_D   1                       /* a directory, before its entries */
#define FTW_DNR 2                       /* a directory that cannot be read */
#define FTW_NS  3                       /* stat failed */
#define FTW_SL  4                       /* a symbolic link (FTW_PHYS) */
#define FTW_DP  5                       /* a directory, after its entries (FTW_DEPTH) */
#define FTW_SLN 6                       /* a symbolic link to nothing */
#define FTW_PHYS  1
#define FTW_MOUNT 2
#define FTW_CHDIR 4
#define FTW_DEPTH 8
struct FTW { int base, level; };        /* the name's offset in the path; depth below the first path */
int ftw(const char *path, int (*fn)(const char *, const struct stat *, int), int nopenfd);
int nftw(const char *path, int (*fn)(const char *, const struct stat *, int, struct FTW *), int nopenfd, int flags);
#endif
