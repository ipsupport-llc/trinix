# GETOPT_LONG(3)

## NAME

getopt_long, getopt_long_only - parse long command-line options

## SYNOPSIS

    #include <getopt.h>

    struct option {
        const char *name;
        int has_arg;          /* no_argument, required_argument, optional_argument */
        int *flag;
        int val;
    };

    int getopt_long(int argc, char **argv, const char *opts,
                    const struct option *longopts, int *longindex);
    int getopt_long_only(int argc, char **argv, const char *opts,
                         const struct option *longopts, int *longindex);

## DESCRIPTION

**getopt_long** works as POSIX getopt (<unistd.h>) for the short options in *opts* and
also takes long ones, named in *longopts* (the last entry all zero):
`--name`, `--name=value` and, for one that requires an argument,
`--name value`. A unique prefix of a name is taken for it; a prefix of
several names that differ is ambiguous. When an option is found,
*longindex* (if not null) gets its index in *longopts*; if its *flag*
is not null, `*flag` is set to *val* and 0 is returned, else *val* is.
An optional argument is only taken from `--name=value`.

**getopt_long_only** also takes a long option after a single `-`
(`-name`), unless the argument is one or more short options *opts*
knows.

As with getopt, *optind*, *optarg* and *optopt* say where the
parse is and what it found, `--` ends the options, and the first
argument that is not an option ends them too: options are not permuted.
A wrong option prints a message unless *opterr* is 0 or *opts* starts
with `:`.

## RETURN VALUE

The short option's character, a long option's *val* (or 0 when it set
a flag), `?` for an unknown, ambiguous or misused option, `:` for a
missing argument when *opts* starts with `:`, and -1 at the end of the
options.

## STANDARDS

Not in POSIX. As in the BSDs and glibc, without argument permutation
(glibc's POSIXLY_CORRECT behavior).

## SEE ALSO

intro(3)
