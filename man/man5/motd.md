# MOTD(5)

## NAME

motd - the greeting after login

## SYNOPSIS

    /etc/motd

## DESCRIPTION

A login shell (sh(1) started as `-sh` by login(8) or su -) prints
/etc/motd after it has read /etc/profile and ~/.profile, before the
first prompt. Without the file it prints a short line of its own.

The file is plain text. An install writes trinix's own greeting into
it, which names the release (and the machine, but on trivm), and
replaces it at every install: put your own messages in ~/.profile.

## FILES

- /etc/motd

## STANDARDS

Not in POSIX; as on other Unix systems, except that the shell prints
it rather than login. dropbear(8) does not print it a second time.

## SEE ALSO

sh(1), login(8), passwd(5)
