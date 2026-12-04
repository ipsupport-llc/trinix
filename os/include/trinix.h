/* trinix.h - trinix-specific calls */
#ifndef _TRINIX_H
#define _TRINIX_H
struct procinfo { long pid, ppid, state, pages, cputicks; char name[16]; };
#define TICK_MS 10
int procinfo(int slot, struct procinfo *pi);    /* state: 0 free, 1-2 runnable, 3 sleeping, 4 zombie, 5 stopped */
#define NPROC 64                       /* slots: threads count */
/* loadable kernel modules (insmod, rmmod; os/kernel/module.c) */
struct modreq { long base, image, len, name, init, fini; };
long modalloc(long trytes);
int modload(struct modreq *r);
int modunload(char *name);
#endif
