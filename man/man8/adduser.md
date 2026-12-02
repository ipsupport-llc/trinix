# ADDUSER(8)

## NAME

adduser - create a user account, its group and its home directory

## SYNOPSIS

    adduser NAME [PASSWORD]

## DESCRIPTION

**adduser** adds the user NAME to the system. It takes the next free
user id from 1000 up (one more than the highest uid in /etc/passwd,
and at least 1000), and makes a group of the same name whose gid is
the uid, or the next gid after it that no group has.

It writes, in this order:

- a line to /etc/shadow with the password hash (the file is kept at
  mode 600);
- `NAME:x:UID:GID:NAME:/home/NAME:/bin/sh` to /etc/passwd;
- `NAME:x:GID:` to /etc/group;

and then makes /home/NAME (mode 755) owned by the new user and group.
The shadow line comes first, so /etc/passwd never names an account
whose hash is missing.

With PASSWORD, the hash is a SHA-512 crypt hash with a fresh salt,
made by crypt(3). Without it the hash is empty and the account has no
password: login(8) lets the user in without asking. Set one later
with passwd(1).

NAME must be 1 to 32 letters, digits, `.`, `_` and `-`, and may not
begin with `-` or `.`. A name with a `:`, a newline or a `/` could
otherwise add lines of its own to the account files or put the home
elsewhere. A user or a group of that name must not exist yet.

Only root may run it. On success it prints the new account's uid,
gid and home.

## EXIT STATUS

0 when the account was made (a home directory that could not be made
is reported but does not fail it), 1 on an error (not root, a bad or
taken name, a file that could not be written), 2 for a wrong command
line.

## FILES

- `/etc/passwd`, `/etc/group`: the accounts and groups (passwd(5),
  group(5)).
- `/etc/shadow`: the password hashes (shadow(5)).
- `/home/NAME`: the new home directory.

## EXAMPLES

    adduser alice              # no password yet
    passwd alice               # set one
    adduser bob 'correct horse'

## STANDARDS

Not in POSIX. trinix's adduser takes no options: the shell is always
/bin/sh, the home always /home/NAME, the comment field the name, and
the user is in no group but its own. There is no command to remove an
account; edit the three files by hand.

## SEE ALSO

passwd(1), su(1), id(1), login(8), passwd(5), group(5), shadow(5),
crypt(3)
