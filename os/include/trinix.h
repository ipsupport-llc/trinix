/* trinix.h - trinix-specific calls */
#ifndef _TRINIX_H
#define _TRINIX_H
struct procinfo { long pid, ppid, state, pages, cputicks; char name[16]; };
#define TICK_MS 10
/* slot 0, 1, ... until it fails (EINVAL): the kernel's table grows as
 * threads are made. state: 0 free, 1-2 runnable, 3 sleeping, 4 zombie, 5 stopped */
int procinfo(int slot, struct procinfo *pi);
/* loadable kernel modules (insmod, rmmod; os/kernel/module.c) */
struct modreq { long base, image, len, name, init, fini; };
long modalloc(long trytes);
int modload(struct modreq *r);
int modunload(char *name);
#endif
