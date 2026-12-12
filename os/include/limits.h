#ifndef _LIMITS_H
#define _LIMITS_H
/* the machine's sizes of the C types (docs/ARCH.md step C2), chosen as
 * os/kernel/kernel.h chooses machine.h */
#if defined(__trivm__)
#include "arch/trivm/limits.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/limits.h"
#elif defined(__riscv)
#include "arch/riscv64/limits.h"
#elif defined(__x86_64__)
#include "arch/x86_64/limits.h"
#else
#error "trinix: unknown machine"
#endif
/* trinix's own limits */
#define PATH_MAX 1024
#define NAME_MAX 255
#define LINE_MAX 2048
#ifdef __trivm__
#define ARG_MAX 177147                  /* exec's arguments and environment: trytes (3^11) */
#else
#define ARG_MAX 262144                  /* bytes (256 KiB) */
#endif
#define PIPE_BUF 2187
#define HOST_NAME_MAX 63
#define LOGIN_NAME_MAX 32
#define TTY_NAME_MAX 32
#define NZERO 20
#define _POSIX_PATH_MAX 256
#define _POSIX_NAME_MAX 14
#define _POSIX_HOST_NAME_MAX 255
#define _POSIX_LOGIN_NAME_MAX 9
#define _POSIX2_LINE_MAX 2048
#define IOV_MAX 16
#define _POSIX_ARG_MAX 4096
#define _POSIX_OPEN_MAX 16
#define _XOPEN_PATH_MAX 256
#endif
