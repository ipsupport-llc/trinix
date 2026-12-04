# JAIL(2)

## NAME

jail, jail_attach, jail_get, jail_remove - jails

## SYNOPSIS

    #include <sys/jail.h>

    struct jail { char *path, *name, *hostname; long ip4, persist; };
    struct jailinfo { long jid, ip4, persist, nproc;
                      char name[JAIL_NAME], hostname[JAIL_HOST], path[JAIL_PATH]; };

    int jail(struct jail *j);                                /* 98 */
    int jail_attach(int jid);                                /* 99 */
    int jail_get(int jid, int next, struct jailinfo *ji);    /* 100 */
    int jail_remove(int jid);                                /* 101 */

## DESCRIPTION

**jail** makes a jail of the directory *path* (absolute, not `/`) and
puts the calling process in it: its root and working directory become
that directory. *name* (letters, digits, `-`, `_`, not all digits;
null: the jid) and *hostname* (null: the name) are the jail's; *ip4*
is `JAIL_IP4_INHERIT` (the system's network) or `JAIL_IP4_DISABLE` (no
AF_INET sockets); with *persist* the jail stays when no process is
left in it, else it goes with its last process. It returns the new
jid.

**jail_attach** puts the calling process in jail *jid*, its root and
working directory the jail's `/`. The process must have one thread
and no directory open: a directory of the host's would be a way out
(a lookup can start there), so the call fails with EPERM; other
descriptors stay open (jexec(8) closes those above 2).

**jail_get** fills *ji* about jail *jid* and returns its jid; with
*next* set, about the first jail whose jid is *jid* or more (jls(8)
walks them so). *jid* 0 (and *next* 0) is the caller's own jail. A
jailed process gets its own jail only, with path `/`.

**jail_remove** sends SIGKILL to every process in jail *jid* and takes
its persist away: the jail goes once its processes have.

### What a jail is

Fork keeps a process in its jail, and nothing takes it out. Pathname
lookup never goes above the jail's `/`: `..` there is `/` itself, also
from a chroot(2) made inside the jail, and an absolute symbolic link
starts at it. A jail's processes see and signal only each other:
kill(2) of another process fails with ESRCH, so do getpgid and getsid,
procinfo shows its slot empty, and the jail's `/proc` (procfs, shown
where the jail's `/proc` is) holds the jail's processes and cpuinfo,
meminfo, loadavg, stat, uptime, version, mounts, filesystems and self,
not the kernel log, sysctl, partitions, devices, interrupts, modules
or the boot's information; what it hides is refused also through a
descriptor opened before the process entered. Nothing changes /proc
or its files (mode, owner, times, names, links, size), in a jail or
not. netstat in a jail lists the jail's sockets; F_GETLK names no
holder outside it; setpgid joins only a group of the caller's session.
gethostname(3) is the jail's hostname.

In a jail, root may not: load or unload modules (EPERM); make a device
with mknod (EPERM); open a disk or console device (EPERM); open a
pseudo-terminal that the host or another jail opened (EPERM; its own
are fine); remount (EPERM); power off or reboot (EPERM); add to the
kernel log (EPERM); change an interface's flags or addresses or the
route (EPERM); open a raw socket or an ICMP datagram socket, so no
ping (EPERM); write a sysctl (EPERM); raise a hard RLIMIT_NOFILE
past the system's (EPERM) or go past the open-file limit; lower a nice
value (EACCES); take a terminal from another session (EPERM); call
jail, jail_attach or jail_remove (EPERM). Everything else root does on
its own files, it may do.

## EXIT STATUS

jail and jail_get return a jid, jail_attach and jail_remove 0; -1 and
`errno` on failure.

### Errors

- **EPERM**: jail, jail_attach, jail_remove by a process that is not
  root, or that is in a jail; jail and jail_attach by a process with a
  directory open.
- **EINVAL**: a path that is relative or `/`, a bad name or ip4, a jid
  that is not a jail (jail_attach, jail_remove).
- **EEXIST**: a jail of that name exists.
- **ENOTDIR**, **ENOENT**: *path* is not a directory, or not there.
- **EAGAIN**: there are 32 jails.
- **EBUSY**: jail_attach or jail from a process of several threads.
- **ENOENT**: jail_get: no such jail (or not the caller's own).
- **EFAULT**: an argument outside the process.

## STANDARDS

Not in POSIX. FreeBSD's jails in their parts above; these four calls
are trinix's own (FreeBSD's jail_set and jail_get take lists of named
parameters). No nested jails, jail addresses or resource limits.

## SEE ALSO

jail(8), jexec(8), jls(8), mkjail(8), jail.conf(5), chroot(2), kill(2), procinfo(2)
