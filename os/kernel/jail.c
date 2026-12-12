/* jail.c - jails, as FreeBSD has them (docs/OS.md "Jails"; jail(2)).
 *
 * A jail is a directory tree that its processes take as / and never
 * leave (namex_at stops `..` at its root, a chroot inside it included),
 * a name, a hostname, and an IPv4 mode: the system's network
 * (inherit) or none (disable). Its processes see and signal only each
 * other (jail_sees), and its root is root for its own files but not
 * for the machine: the places that check uid 0 for something a jail
 * must not do ask jailed() too (modules, devices, the disk, power,
 * the kernel log, interfaces, raw sockets, limits, remount, jails).
 *
 * A process enters a jail by jail (create and enter) or jail_attach;
 * fork keeps it there, and nothing takes it out. A jail lives while it
 * has processes, or for ever with persist until jail_remove, which
 * kills what runs in it. Calls 98-101, root on the host only (no
 * nesting); jail_get also tells a jailed process about its own jail.
 */
#include "kernel.h"
#include "net.h"

static struct prison prisons[NJAIL];
static int next_jid = 1;

static struct prison *jail_of(struct proc *p) { return p && p->tg ? p->tg->jail : 0; }

int jailed(void) { return jail_of(cur) != 0; }

int jail_sees(struct proc *p) { return cur->jid == 0 || p->jid == cur->jid; }

struct inode *jail_root(void)
{
    struct prison *j = jail_of(cur);
    return j ? j->root : 0;
}

int jail_ip4(void)
{
    struct prison *j = jail_of(cur);
    return j && j->ip4 ? -EAFNOSUPPORT : 0;
}

static struct prison *by_jid(long jid)
{
    for (int i = 0; i < NJAIL; i++)
        if (prisons[i].used && prisons[i].jid == jid) return &prisons[i];
    return 0;
}

static void prison_free(struct prison *j)
{
    if (j->root) iput(j->root);
    j->root = 0;
    j->used = 0;
}

/* fork: the child's process is in its parent's jail */
void jail_fork(struct tgroup *g, struct tgroup *cg)
{
    g->jail = cg->jail;
    if (g->jail) g->jail->ntg++;
}

void jail_leave(struct tgroup *g)
{
    struct prison *j = g->jail;
    g->jail = 0;
    if (!j) return;
    if (--j->ntg <= 0 && (!j->persist || j->dying)) prison_free(j);
}

/* the caller's process goes into j: its / and working directory become
 * the jail's root. One thread only: another could hold a lookup in the
 * tree it leaves. No open directory (below) */
static long attach(struct prison *j)
{
    struct tgroup *g = cur->tg;
    if (g->nthreads > 1) return -EBUSY;
    /* an open directory is a way out (atbase starts a lookup there, and
     * `..` from it is the host's): such a process does not enter */
    for (long fd = 0; fd < g->nofile; fd++) {
        struct file *f = g->ofile[fd];
        if (f && f->type == FD_INODE && f->ip && f->ip->type == T_DIR) return -EPERM;
    }
    if (cur->atbase) return -EPERM;
    g->jail = j;
    j->ntg++;
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).tg == g) PROC_AT(i).jid = j->jid;
    if (g->root) iput(g->root);
    g->root = idup(j->root);
    iput(g->cwd);
    g->cwd = idup(j->root);
    safestrcpy(g->cwdpath, "/", MAXPATH);
    return 0;
}

/* a name: letters, digits, '-' and '_', not all digits (that is a jid) */
static int good_name(char *s)
{
    int digits = 1;
    if (!s[0]) return 0;
    for (int i = 0; s[i]; i++) {
        char c = s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return 0;
        if (c < '0' || c > '9') digits = 0;
    }
    return !digits;
}

/* jail(&params): params is { path, name, hostname, ip4, persist },
 * the first three user strings (name and hostname may be 0); a new
 * jail that the caller enters -> its jid */
static long jail_create(long va)
{
    long a[5];
    char path[MAXPATH], name[JAIL_NAME], host[JAIL_HOST];
    if (copyin(cur, (char *)a, va, sizeof a) < 0) return -EFAULT;
    if (copyinstr(cur, path, a[0], MAXPATH) < 0) return -EFAULT;
    name[0] = host[0] = 0;
    if (a[1] && copyinstr(cur, name, a[1], JAIL_NAME) < 0) return -EFAULT;
    if (a[2] && copyinstr(cur, host, a[2], JAIL_HOST) < 0) return -EFAULT;
    if (a[3] != 0 && a[3] != 1) return -EINVAL;
    if (path[0] != '/' || (name[0] && !good_name(name))) return -EINVAL;
    for (int i = 0; i < NJAIL; i++)
        if (name[0] && prisons[i].used && !kstrcmp(prisons[i].name, name)) return -EEXIST;
    struct inode *ip = namei(path);
    if (!ip) return -namei_err;
    if (ip->type != T_DIR) { iput(ip); return -ENOTDIR; }
    if (ip->inum == ROOTINO) { iput(ip); return -EINVAL; }   /* the whole machine is no jail */
    struct prison *j = 0;
    for (int i = 0; i < NJAIL && !j; i++) if (!prisons[i].used) j = &prisons[i];
    if (!j) { iput(ip); return -EAGAIN; }
    kmemset((char *)j, 0, sizeof *j);
    j->used = 1;
    j->jid = next_jid++;
    j->ip4 = (int)a[3];
    j->persist = a[4] != 0;
    j->root = ip;
    safestrcpy(j->path, path, MAXPATH);
    if (name[0]) safestrcpy(j->name, name, JAIL_NAME);
    else {                                          /* its jid */
        char *p = j->name;
        long n = j->jid, d = 1;
        while (d * 10 <= n) d *= 10;
        for (; d; d /= 10) *p++ = (char)('0' + n / d % 10);
        *p = 0;
    }
    safestrcpy(j->host, host[0] ? host : j->name, JAIL_HOST);
    long r = attach(j);
    if (r < 0) { prison_free(j); return r; }
    return j->jid;
}

static long jail_attach_call(long jid)
{
    struct prison *j = by_jid(jid);
    if (!j || j->dying) return -EINVAL;
    return attach(j);
}

/* jail_get(jid, how, &info): how 0 that jail (jid 0: the caller's own),
 * how 1 the first with a jid at least jid, for jls. A jailed caller
 * sees its own jail only */
static long jail_get(long jid, long how, long va)
{
    struct prison *j = 0, *own = jail_of(cur);
    if (how != 0 && how != 1) return -EINVAL;
    if (jid == 0 && how == 0) j = own;
    else if (how == 0) j = by_jid(jid);
    else
        for (int i = 0; i < NJAIL; i++)
            if (prisons[i].used && prisons[i].jid >= jid && (!j || prisons[i].jid < j->jid)) j = &prisons[i];
    if (!j || (own && j != own)) return -ENOENT;
    struct kjailinfo k;
    kmemset((char *)&k, 0, sizeof k);
    k.jid = j->jid;
    k.ip4 = j->ip4;
    k.persist = j->persist;
    k.nproc = j->ntg;
    safestrcpy(k.name, j->name, JAIL_NAME);
    safestrcpy(k.host, j->host, JAIL_HOST);
    safestrcpy(k.path, own ? "/" : j->path, JAIL_PATH);   /* inside, its path is / */
    if (copyout(cur, va, (char *)&k, sizeof k) < 0) return -EFAULT;
    return j->jid;
}

/* jail_remove(jid): SIGKILL to everything in it; it goes when the last
 * process has gone (at once when there is none) */
static long jail_remove(long jid)
{
    struct prison *j = by_jid(jid);
    if (!j) return -EINVAL;
    j->persist = 0;
    j->dying = 1;
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).state != P_ZOMBIE && PROC_AT(i).tg && PROC_AT(i).tg->jail == j)
            send_sig(&PROC_AT(i), SIGKILL);
    if (j->ntg <= 0) prison_free(j);
    return 0;
}

long sys_jail(long num, long a1, long a2, long a3)
{
    if (num == 100) return jail_get(a1, a2, a3);
    if (cur->uid != 0 || jailed()) return -EPERM;   /* root on the host: no nesting */
    switch (num) {
    case 98: return jail_create(a1);
    case 99: return jail_attach_call(a1);
    case 101: return jail_remove(a1);
    }
    return -ENOSYS;
}
