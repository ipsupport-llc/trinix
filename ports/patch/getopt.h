/* getopt.h - getopt_long(3), which trinix's libc does not have; the
 * code is in compat.c, under a name of its own (TRINIX.md). It does
 * not permute: options come before the operands. trinix's own file. */
#ifndef _GETOPT_H
#define _GETOPT_H
#include <unistd.h>
#define getopt_long compat_getopt_long
#define optreset compat_optreset
#define no_argument 0
#define required_argument 1
#define optional_argument 2
struct option {
	const char *name;
	int has_arg;
	int *flag;
	int val;
};
extern int optreset;
int getopt_long(int argc, char *const *argv, const char *opts,
                const struct option *lo, int *idx);
#endif
