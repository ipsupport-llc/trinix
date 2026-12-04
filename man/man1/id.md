# ID(1)

## NAME

id - print user and group ids

## SYNOPSIS

    id [USER]

## DESCRIPTION

Without an argument **id** prints the real user id and the real group
id of the process, each with its name from /etc/passwd and /etc/group:

    uid=1000(user) gid=1000(user)

When the effective user id differs from the real one (in a set-user-ID
program), ` euid=N(name)` follows. A name missing from the files is
shown as `?`.

With USER it prints the user id and the primary group id that
/etc/passwd gives that user.

## EXIT STATUS

0, or 1 when USER is not in /etc/passwd.

## FILES

- `/etc/passwd`: user names and ids.
- `/etc/group`: group names.

## EXAMPLES

    id
    id root

## STANDARDS

POSIX's id also prints the other groups a user is in and has the
options -G, -g, -u, -n and -r. This one has no options and prints only
the user, the primary group and a differing effective user; the
other groups are in /etc/group.

## SEE ALSO

whoami(1), logname(1), su(1), getuid(2), passwd(5), group(5)
