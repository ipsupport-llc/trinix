# LS(1)

## NAME

ls - list the files of a directory

## SYNOPSIS

    ls [-1AacdFfHhiLlnpqRrSUtu] [FILE...]

## DESCRIPTION

**ls** lists each FILE: a directory by its contents, anything else by
its own name. Without FILE it lists the current directory. Names that
are not directories come first, then each directory under a heading
`NAME:` when there is more than one thing to show.

The names are printed one to a line, in the order of their bytes
(`strcmp`), unless an option sorts them otherwise. Names starting with
a dot are left out unless -a or -A is given.

The long format (-l) shows, for each file, its type and permissions,
its number of links, its owner and group, its size, the time it was
last modified and its name; a symbolic link is followed by `->` and
its target. The time is `Mon DD HH:MM`, or `Mon DD  YYYY` for a file
older than six months. The first character of the mode is `-` for a
regular file, `d` directory, `l` symbolic link, `c` device, `p` FIFO
or `s` socket.

## OPTIONS

- **-1**: one name to a line. ls always lists that way; in this
  version -1 also turns on -q.
- **-A**: show names starting with a dot, except `.` and `..`.
- **-a**: show every name, `.` and `..` among them.
- **-c**: use the time of the last status change for -l and -t.
- **-d**: list a directory as itself, not its contents.
- **-F**: mark the type after each name: `/` directory, `@` symbolic
  link, `|` FIFO, `=` socket, `*` executable.
- **-f**: do not sort, and show every name (-a and -U).
- **-H**: follow a symbolic link named on the command line.
- **-h**: with -l, sizes as 1.5K, 20.0M and so on (powers of 1024).
- **-i**: print each file's inode number before it.
- **-L**: follow every symbolic link, those found inside directories
  too.
- **-l**: the long format.
- **-n**: the long format with the owner and group as numbers.
- **-p**: put `/` after a directory's name.
- **-q**: print a character that cannot be printed as `?`.
- **-R**: list the directories found inside, recursively.
- **-r**: reverse the order of the sort.
- **-S**: sort by size, the largest first.
- **-t**: sort by time, the newest first.
- **-U**: do not sort: the order of the directory.
- **-u**: use the time of the last access for -l and -t.

## EXIT STATUS

0, or 1 when a directory could not be read. A FILE that does not
exist is an error that stops ls at once.

## EXAMPLES

    ls -l /etc
    ls -a ~             # the dot files too
    ls -lt | head -5    # the five newest
    ls -d */            # only the directories

## STANDARDS

POSIX ls without -C, -g, -k, -m, -o, -s and -x, and without columns:
the output is always one name to a line. -h and -U are extensions;
-1 doubling as -q is this version's own.

On trinix a file keeps one time, so -c and -u show the same time as
the default. Sizes on trivm are in trytes. The owner and group names
come from /etc/passwd and /etc/group, and the times are in UTC.

## SEE ALSO

du(1), find(1), chmod(1), stat(2), passwd(5), group(5)
