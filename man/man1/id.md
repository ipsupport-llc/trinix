# ID(1)

## NAME

id - print user and group ids

## SYNOPSIS

    id [-u] [USER]

## DESCRIPTION

Without an argument **id** prints the real user id and the real group
id of the process, each with its name from /etc/passwd and /etc/group:

    uid=1000(user) gid=1000(user)

When the effective user id differs from the real one (in a set-user-ID
program), ` euid=N(name)` follows. A name missing from the files is
shown as `?`.

With USER it prints the user id and the primary group id that
/etc/passwd gives that user.

## OPTIONS

- **-u** prints only the effective numeric user ID, or the numeric
  ID of *USER* when given.

## EXIT STATUS

0 on success. 1 on invalid usage or an unknown user.

## FILES

- `/etc/passwd`: user names and ids.
- `/etc/group`: group names.

## EXAMPLES

    id
    id root
    id -u

## STANDARDS

The **-u** option follows POSIX. The default output shows the real
user and primary group and a differing effective user. The POSIX
options **-G**, **-g**, **-n** and **-r** are unavailable.

## SEE ALSO

whoami(1), logname(1), su(1), getuid(2), passwd(5), group(5)
