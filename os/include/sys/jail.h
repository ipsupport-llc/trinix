#ifndef _SYS_JAIL_H
#define _SYS_JAIL_H
/* jails (jail(2), docs/OS.md "Jails"): a tree its processes take as /,
 * a name, a hostname and an IPv4 mode. trinix's own calls; FreeBSD's
 * jail_set and jail_get take name-value lists instead */
#define JAIL_NAME 32                    /* with its 0 */
#define JAIL_HOST 64
#define JAIL_PATH 1024                  /* PATH_MAX */
#define JAIL_IP4_INHERIT 0              /* the system's network */
#define JAIL_IP4_DISABLE 1              /* no AF_INET sockets */
struct jail { char *path, *name, *hostname; long ip4, persist; };
struct jailinfo { long jid, ip4, persist, nproc; char name[JAIL_NAME], hostname[JAIL_HOST], path[JAIL_PATH]; };
int jail(struct jail *j);               /* a new jail, which the caller enters: its jid */
int jail_attach(int jid);               /* enter jail jid (a process of one thread) */
int jail_get(int jid, int next, struct jailinfo *ji);   /* jid 0: the caller's own; next: the first from jid on */
int jail_remove(int jid);               /* kill what runs in it; it goes once empty */
#endif
