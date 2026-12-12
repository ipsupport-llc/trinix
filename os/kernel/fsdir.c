/* fsdir.c - ordered TFS directory entry writes, unlink and rename. */
#include "kernel.h"

/* First write the name in an unused slot. The entry may cross a block
 * boundary, but its aligned inode word never does: publish that last. */
static long dir_reserve(struct inode *dp, char *name)
{
    char de[DIRENT];
    long off;
    if (is_proc_dir(dp)) return -EACCES;
    if (fs_ro_inode(dp)) return -EROFS;
    if (!dp->nlink) return -ENOENT;
    struct inode *ip = dirlookup(dp, name, 0);
    if (ip) { iput(ip); return -EEXIST; }
    if (kstrlen(name) > NAMEMAX) return -ENAMETOOLONG;
    for (off = 0; off < dp->size; off += DIRENT) {
        readi(dp, 0, (long)de, off, DIRENT);
        if (getword(de) == 0) break;
    }
    kmemset(de, 0, DIRENT);
    safestrcpy(de + WORD, name, DIRSIZ);
    long n = writei(dp, 0, (long)de, off, DIRENT);
    if (n != DIRENT) return n < 0 ? n : -ENOSPC;
    fs_order();
    return off;
}

static void dir_setinum(struct inode *dp, long off, long inum)
{
    if (writei(dp, 0, (long)&inum, off, WORD) != WORD) panic("directory inode word");
}

int dirlink(struct inode *dp, char *name, long inum)
{
    long off = dir_reserve(dp, name);
    if (off < 0) return (int)off;
    dir_setinum(dp, off, inum);
    return 0;
}

static int dir_isempty(struct inode *dp)
{
    char de[DIRENT];
    for (long off = 0; off < dp->size; off += DIRENT) {
        readi(dp, 0, (long)de, off, DIRENT);
        if (getword(de) && kstrcmp(de + WORD, ".") && kstrcmp(de + WORD, "..")) return 0;
    }
    return 1;
}

long sys_unlink(long pva)
{
    char path[MAXPATH], name[DIRSIZ];
    long off;
    int err = getpath(pva, path);
    if (err) return err;
    struct inode *dp = nameiparent(path, name);
    if (!dp) return -ENOENT;
    if (!kstrcmp(name, ".") || !kstrcmp(name, "..")) { iput(dp); return -EINVAL; }
    if (is_proc_dir(dp) || !permitted(dp, 2)) { iput(dp); return -EACCES; }
    if (fs_ro_inode(dp)) { iput(dp); return -EROFS; }
    struct inode *ip = dirlookup(dp, name, &off);
    if (!ip) { iput(dp); return -ENOENT; }
    if (fs_covered(ip)) { iput(ip); iput(dp); return -EBUSY; }   /* a file system is mounted on it */
    if (ip->type == T_DIR && !dir_isempty(ip)) { iput(ip); iput(dp); return -ENOTEMPTY; }
    dir_setinum(dp, off, 0);
    fs_order();       /* the name is gone before its inode can be recycled */
    if (ip->type == T_DIR) { dp->nlink--; iupdate(dp); }   /* its ".." is gone */
    ip->nlink--;
    iupdate(ip);
    iput(ip);
    iput(dp);
    return 0;
}

/* Follow on-disk parents, including those above a chroot or /usr alias. */
static int rename_cycle(struct inode *ip, struct inode *np)
{
    struct inode *p = idup(np);
    int bad = 1;
    for (long n = 0; p && n < mounts[p->dev].sb.ninodes; n++) {
        if (p == ip) break;
        if (p->inum == ROOTINO) { bad = 0; break; }
        long off;
        struct inode *next = dirlookup(p, "..", &off);
        iput(p);
        p = next;
    }
    iput(p);
    return bad;
}

long sys_rename(long ova, long nva)
{
    char op[MAXPATH], np[MAXPATH], oname[DIRSIZ], nname[DIRSIZ];
    long ooff;
    int err = getpath(ova, op);
    if (err) return err;
    if ((err = getpath(nva, np)) != 0) return err;
    struct inode *odp = nameiparent(op, oname);
    if (!odp) return -namei_err;
    if (!permitted(odp, 2)) { iput(odp); return -EACCES; }
    if (is_proc(odp)) { iput(odp); return -EACCES; }   /* /proc's names are the kernel's */
    struct inode *ip = dirlookup(odp, oname, &ooff);
    if (!ip || !kstrcmp(oname, ".") || !kstrcmp(oname, "..")) {
        if (ip) iput(ip);
        iput(odp);
        return ip ? -EINVAL : -ENOENT;
    }
    struct inode *ndp = nameiparent(np, nname);
    if (!ndp || ndp == ip || !permitted(ndp, 2) || is_proc(ndp) || is_proc(ip) || ndp->dev != odp->dev ||
        fs_covered(ip)) {
        int e = !ndp ? -namei_err : ndp == ip ? -EINVAL : ndp->dev != odp->dev ? -EXDEV : fs_covered(ip) ? -EBUSY : -EACCES;
        if (ndp) iput(ndp);
        iput(ip);
        iput(odp);
        return e;
    }
    struct inode *old = dirlookup(ndp, nname, 0);
    if (old == ip) {                  /* the same file (a name or another link of it): nothing to do */
        iput(old);
        iput(ndp);
        iput(ip);
        iput(odp);
        return 0;
    }
    if (old) {
        int bad = old->type == T_DIR || ip->type == T_DIR;
        iput(old);
        if (bad) { iput(ndp); iput(ip); iput(odp); return -EEXIST; }
        iput(ndp);
        iput(ip);
        iput(odp);
        if ((err = (int)sys_unlink(nva)) < 0) return err;
        return sys_rename(ova, nva);
    }
    int moving_dir = ip->type == T_DIR;
    long doff = 0;
    if (fs_ro_inode(odp)) err = -EROFS;
    else if (moving_dir && rename_cycle(ip, ndp)) err = -EINVAL;
    else if (moving_dir && odp != ndp) {
        struct inode *parent = dirlookup(ip, "..", &doff);
        if (parent != odp) err = -EIO;
        iput(parent);
    }
    long noff = err ? err : dir_reserve(ndp, nname);
    if (noff < 0) { iput(ndp); iput(ip); iput(odp); return noff; }

    if (moving_dir) {
        /* At the crash boundary fsck can reconnect an orphan, but it
         * cannot choose between two names for the same directory. */
        dir_setinum(odp, ooff, 0);
        if (odp != ndp) dir_setinum(ip, doff, ndp->inum);
        fs_order();
        dir_setinum(ndp, noff, ip->inum);
        if (odp != ndp) {
            odp->nlink--;
            iupdate(odp);
            ndp->nlink++;
            iupdate(ndp);
        }
    } else {
        dir_setinum(ndp, noff, ip->inum);
        fs_order();
        dir_setinum(odp, ooff, 0);
    }
    iput(ndp);
    iput(ip);
    iput(odp);
    return 0;
}
