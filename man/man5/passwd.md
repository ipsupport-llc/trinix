# PASSWD(5)

## NAME

passwd - the user accounts

## SYNOPSIS

    /etc/passwd

    name:password:uid:gid:comment:home:shell

## DESCRIPTION

/etc/passwd has a line for each account, seven fields separated by
colons:

- **name**: the login name.
- **password**: `x` when the hash is in /etc/shadow (shadow(5)), as it
  is for every account trinix makes; `*` or `!` for an account nobody
  can log in to with a password; any other text is taken as a hash
  (an old inline entry). An empty field is an account without a
  password.
- **uid**, **gid**: the user id and the primary group id (group(5)).
  0 is root.
- **comment**: free text, a full name.
- **home**: the home directory, where login(8) and su(1) start the
  shell and HOME points.
- **shell**: the program login(8) starts; /sbin/nologin (nologin(8))
  for an account that only runs a service.

Everyone may read the file; only root writes it. getpwent, getpwnam
and getpwuid read it, and give a caller who can read /etc/shadow (root:
login, su, passwd, dropbear) the hash from there in place of `x`.

A new disk has root (uid 0), user (1000, home /home/user) and httpd
(80, the web server's account, no login). root and user have no
password until passwd(1) sets one; dropbear(8) refuses accounts
without one.

## FILES

- /etc/passwd
- /etc/shadow: the hashes (shadow(5)).

## EXAMPLES

    user:x:1000:1000:trinix user:/home/user:/bin/sh

## STANDARDS

The format of other Unix systems. An install of a new trinix keeps the
file and adds the system's own accounts when they are missing.

## SEE ALSO

shadow(5), group(5), passwd(1), adduser(8), login(8), su(1), id(1)
