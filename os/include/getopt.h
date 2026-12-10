#ifndef _GETOPT_H
#define _GETOPT_H
/* getopt_long, getopt_long_only (as the BSDs and glibc have them):
 * --name, --name=value or --name value, a unique prefix of a name, an
 * option's flag set to its val. Options are not permuted: the first
 * argument that is not an option ends them, as POSIX getopt does. */
#include <unistd.h>
#define no_argument 0
#define required_argument 1
#define optional_argument 2
struct option {
    const char *name;
    int has_arg;
    int *flag;
    int val;
};
int getopt_long(int argc, char **argv, const char *opts, const struct option *longopts, int *longindex);
int getopt_long_only(int argc, char **argv, const char *opts, const struct option *longopts, int *longindex);
#endif
