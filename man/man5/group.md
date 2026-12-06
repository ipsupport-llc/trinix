# GROUP(5)

## NAME

group - the groups

## SYNOPSIS

    /etc/group

    name:password:gid:member,member...

## DESCRIPTION

/etc/group has a line for each group, four fields separated by colons:
the group's name, a password field (unused, `x`), the group id, and
the users who belong to it besides those whose primary group it is
(passwd(5)), separated by commas.

getgrent, getgrnam and getgrgid read it, and so does libc's getgroups:
a process's supplementary groups are the groups that list its user.
getgrouplist(3) queries these memberships for a named account.
The kernel checks permissions with the effective group id alone:
id(1) shows the other groups, but being in one does not open its
files, and initgroups has nothing to set.

A new disk has root (0), wheel (10: root and user), users (100), user
(1000) and httpd (80).

## FILES

- /etc/group

## EXAMPLES

    wheel:x:10:root,user

## STANDARDS

The format of other Unix systems; group passwords and newgrp are not
there.

## SEE ALSO

getgrouplist(3), passwd(5), id(1), chgrp(1), adduser(8)
