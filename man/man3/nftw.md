# NFTW(3)

## NAME

nftw, ftw - walk a file tree

## SYNOPSIS

    #include <ftw.h>

    int nftw(const char *path,
             int (*fn)(const char *name, const struct stat *st, int type, struct FTW *f),
             int nopenfd, int flags);
    int ftw(const char *path,
            int (*fn)(const char *name, const struct stat *st, int type),
            int nopenfd);

    struct FTW { int base, level; };

## DESCRIPTION

**nftw** visits *path* and, if it is a directory, everything below it,
and calls *fn* for each object with its path name, its stat(2)
result, its type and a `struct FTW`: `base` is the offset of the
object's own name in the path name, and `level` its depth below
*path* (0 for *path* itself). The names start with *path* as it was
given (a trailing `/` removed), and a directory's entries come in the
order the directory holds them; `.` and `..` are left out.

The type is one of:

- **FTW_F**: a file (anything that is not a directory or, with
  FTW_PHYS, a symbolic link);
- **FTW_D**: a directory, before its entries;
- **FTW_DP**: a directory, after its entries (with FTW_DEPTH);
- **FTW_DNR**: a directory that cannot be read; its entries are not
  visited;
- **FTW_NS**: an object stat failed on; *st* is zeroed;
- **FTW_SL**: a symbolic link (with FTW_PHYS);
- **FTW_SLN**: a symbolic link whose target does not exist (without
  FTW_PHYS).

*flags* is 0 or more of:

- **FTW_PHYS**: do not follow symbolic links; report them as FTW_SL;
- **FTW_MOUNT**: do not go into another file system than the one
  *path* is on;
- **FTW_DEPTH**: visit a directory after its entries, as FTW_DP,
  instead of before them as FTW_D;
- **FTW_CHDIR**: call *fn* in the directory that holds the object.
  The walk changes directories by path from where it started (there
  is no fchdir) and goes back there at the end.

The walk stops as soon as *fn* returns something other than 0, and
nftw returns that value. A directory's names are read whole and the
directory closed before its entries are visited, so the walk holds no
directory open while *fn* runs: *nopenfd* is not used.

**ftw** is nftw with no flags and the old three-argument *fn*; it
reports a symbolic link to nothing as FTW_NS.

## EXIT STATUS

0 when the whole tree was walked; the value of *fn* when it stopped
the walk; -1 and `errno` when *path* itself cannot be looked at or
the walk fails (memory, a path longer than 1023 characters, a failed
change of directory).

### Errors

- **ENOENT**: *path* does not exist, or is empty.
- **ENAMETOOLONG**: a path name of the walk is longer than 1023
  characters.
- **ENOMEM**: no memory for a directory's names.
- An error of stat(2) or chdir(2) on *path* itself.

## EXAMPLES

    static int show(const char *name, const struct stat *st, int type, struct FTW *f)
    {
        printf("%*s%s\n", f->level * 2, "", name + f->base);
        return 0;
    }
    nftw("/etc", show, 8, FTW_PHYS);

## STANDARDS

POSIX.1 (ftw is marked obsolescent there). Following symbolic links
(no FTW_PHYS), a link to a directory above it makes the walk go round
until the path grows too long: there is no check for loops. The
directories are not sorted.

## SEE ALSO

stat(2), chdir(2), find(1), du(1)
