# MKJAIL(8)

## NAME

mkjail - make a directory tree a jail can run in

## SYNOPSIS

    mkjail [-s] dir [hostname]
    mkjail [-s] [--nonet] -n name

## DESCRIPTION

**mkjail** fills *dir* (absolute, not `/`; made when missing) with
what a jail(8) needs to run trinix's programs: a copy of the running
base, the active tree under /usr (without /usr/src and the network's
weights in /usr/share/nn), with /bin, /sbin and /lib linking into it as
on the host; an /etc of its own; /dev with null, zero, random,
urandom, tty and the pseudo-terminals (no console, no disk); /proc,
/tmp, /root, /home, /var and /pkg.

The copy is a copy, not links: the jail's root may change its files,
which must not be the host's. A jail made so is not updated by
sysupdate(8); make a new one, or copy the new base in yourself.

The jail's /etc has the host's profile, hosts, resolv.conf, pkg.conf,
termcap, rc.subr, crontab, motd and the TLS roots
(/etc/ssl/certs/ca-certificates.crt, for https in pkg and agent); the
system accounts (ids below 1000) of /etc/passwd and /etc/group,
locked in /etc/shadow (a jail is entered with jexec(8));
/etc/hostname with *hostname* (default: the last part of *dir*); an
/etc/rc.conf with no service enabled; and /etc/rc.d and
/etc/defaults linking into its /usr.

Only root makes jails; *dir* must not hold a /usr yet. mkjail counts
the files first, and when the disk has too few inodes left for them
(df -i) or blocks (df) for them it says so and copies nothing. A copy
of the base is about 1000 files and, on trivm, some 11000 blocks: a
disk made before 0.1.0-rc.18 has too few inodes for it (on the host,
`trinix grow`), and a trivm disk of the default size with both base
trees written has too few blocks (`trinix grow --blocks 88573`).

With **-n**, mkjail makes the whole jail *name* in one go: the tree in
/jails/*name* (hostname *name*), then a block for it at the end of
/etc/jail.conf

    name {
        path = "/jails/name";
        host.hostname = "name";
        exec.start = "service -A start";
        exec.stop = "service -A stop";
        persist;
    }

then `jail_enable=YES` in /etc/rc.conf, so the jails start at boot
(when jail_list names jails, *name* is added to it), and last it
starts the jail with `jail -c name`. Its services are those enabled in
its own /etc/rc.conf (`jexec name sysrc httpd_enable=YES`). A name is
letters, digits, `-` and `_`, not only digits, at most 31; mkjail
refuses one that jail.conf has, that a running jail has, or whose
/jails/*name* is there already.

## OPTIONS

- **-s**: copy /usr/src too, so the jail can build trinix.
- **-n** *name*: the whole jail, as above.
- **--nonet**: with -n, a jail without network (`ip4 = disable`).

## EXIT STATUS

0; 1 when something could not be made or copied; 2 for a wrong
command line. With -n, the status of jail -c once the rest is made.

## EXAMPLES

    mkjail -n www
    jexec www sysrc httpd_enable=YES
    jexec www service httpd start

By hand:

    mkdir /jails
    mkjail /jails/www
    jail -c name=www path=/jails/www persist
    jexec www sysrc httpd_enable=YES
    jexec www service httpd start

## SEE ALSO

jail(8), jexec(8), jail.conf(5), pkg(8)
