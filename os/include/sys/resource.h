#ifndef _SYS_RESOURCE_H
#define _SYS_RESOURCE_H
#include <limits.h>
/* Limits (docs/OS.md "Limits"): the kernel keeps RLIMIT_NOFILE and
 * RLIMIT_CORE (on or off); the others read as unlimited. */
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2
typedef long rlim_t;
struct rlimit { long rlim_cur, rlim_max; };
#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_NPROC 6
#define RLIMIT_NOFILE 7
#define RLIMIT_AS 9
#define RLIM_NLIMITS 16
#define RLIM_INFINITY LONG_MAX
/* nice values, -20..19, per process (docs/OS.md "Priorities"): the
 * scheduler gives a process with a higher value fewer turns when others
 * want to run; only root lowers one */
int getpriority(int which, int who);
int setpriority(int which, int who, int prio);
int getrlimit(int res, struct rlimit *r);
int setrlimit(int res, const struct rlimit *r);
/* getrusage: the process's CPU time (all of it counts as user time,
 * from times()); the other fields are 0 */
#include <sys/time.h>
#define RUSAGE_SELF 0
#define RUSAGE_CHILDREN (-1)
struct rusage {
    struct timeval ru_utime, ru_stime;
    long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt, ru_majflt, ru_nswap;
    long ru_inblock, ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw;
};
int getrusage(int who, struct rusage *r);
#endif
