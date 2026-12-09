#ifndef _GRP_H
#define _GRP_H
#include <stddef.h>
struct group { char *gr_name, *gr_passwd; long gr_gid; char **gr_mem; };
struct group *getgrnam(char *name);
struct group *getgrgid(long gid);
struct group *getgrent(void);
void setgrent(void);
void endgrent(void);
/* Primary gid followed by matching /etc/group entries. On entry, *count
 * is the capacity. On return it is the required size; return -1 if short. */
int getgrouplist(const char *user, long gid, long *groups, int *count);
int initgroups(const char *user, long gid);
int setgroups(size_t n, const long *list);
#endif
