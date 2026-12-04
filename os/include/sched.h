#ifndef _SCHED_H
#define _SCHED_H
/* <sched.h>: sched_yield puts the calling thread behind the other
 * runnable ones (round robin); there are no scheduling policies. */
int sched_yield(void);
#endif
