# PASSWD(1)

## NAME

passwd - change a password

## SYNOPSIS

    passwd [USER]

## DESCRIPTION

**passwd** sets a new password for the user who runs it or, run by
root, for USER. Only root may name a user.

A user who is not root is first asked for the current password, when
the account has one. Then the new password is asked twice; the two
must be the same. When standard input is a terminal the typing is not
echoed.

The new password is hashed with SHA-512-crypt (`$6$`, 5000 rounds, a
new random salt from /dev/urandom; crypt(3)) and the hash goes to
/etc/shadow, which only root can read: passwd writes the whole file
anew as /etc/shadow.new with mode 600 and renames it into place,
adding a line for the user when there was none. Then the user's
password field in /etc/passwd becomes `x`, which says the hash is in
/etc/shadow. An empty new password leaves the account without one;
dropbear(8) refuses such accounts.

passwd is set-user-ID root, so it can write the two files.

## EXIT STATUS

0 when the password was changed; 1 when the current password was
wrong, the two new ones differed, the user is unknown, a user other
than root named one, or a file could not be written.

## FILES

- `/etc/shadow`: the password hashes.
- `/etc/passwd`: the accounts.
- `/etc/shadow.new`, `/etc/passwd.new`: the new files, before they are
  renamed into place.

## EXAMPLES

    passwd
    su -c 'passwd alice'

## STANDARDS

POSIX does not specify passwd. This one has no options (no locking,
no ageing, no -d or -l) and does not judge how strong a password is.
The hash format, SHA-512-crypt, is the one of glibc and the BSDs, so
the files can be read by them; on trivm it is computed on trits
(crypt(3)), with the same results.

## SEE ALSO

su(1), login(8), adduser(8), crypt(3), passwd(5), shadow(5)
